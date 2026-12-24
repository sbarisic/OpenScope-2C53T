"""Materialize only the upstream GPL engine sources in the ignored build tree."""
from pathlib import Path
import subprocess
import re

PIN = "71284e2d15ea0c5ef113d79b5f4ac27ecc07d3c6"
URL = "https://github.com/maksidze/DOOM-2C53T.git"
ROOT = Path(__file__).resolve().parents[1] / "firmware/build/engine"
REPO = ROOT / "upstream"


def git(*args):
    return subprocess.check_output(["git", "-C", str(REPO), *args])


def adapt(path, s):
    # Fail on changes in our integration points instead of silently compiling
    # upstream's unrestricted flash access or the old button matrix.
    def replace(old, new):
        nonlocal s
        if s.count(old) != 1:
            raise ValueError(f"{path}: expected one {old!r}")
        s = s.replace(old, new)

    def span(start, end, new):
        nonlocal s
        i = s.index(start)
        s = s[:i] + new + s[s.index(end, i):]

    name = path.name
    if name == "opl2.c":
        # All twelve octaves in the pinned OPL exponential table are
        # exact shifts. Verify the identity at build time, then fit both
        # hot tables in the zero-wait flash window on the link guest.
        start = s.index("static const uint16_t longExpTable[] =")
        table = s[start:s.index("};",start)+2]
        body = re.sub(r"/\*.*?\*/|//[^\n]*", "", table, flags=re.S)
        values = [int(x,0) for x in re.findall(r"0x[0-9a-fA-F]+|\d+",body.split("{")[1])]
        if len(values)!=3072 or any(v != values[i&255] >> (i>>8) for i,v in enumerate(values)):
            raise ValueError(f"{path}: unexpected exponential table")
        replace(table, """#ifdef DOOM_LINK
static const uint16_t expBase[256] __attribute__((section(".text.fast.oplexp"))) = {
""" + ",".join(map(str,values[:256])) + """
};
#define EXP_COUNT 3072u
#define EXP_VALUE(x) (expBase[(x)&255] >> ((x)>>8))
#else
""" + table + """
#define EXP_COUNT (sizeof(longExpTable)/sizeof(longExpTable[0]))
#define EXP_VALUE(x) longExpTable[x]
#endif""")
        i=s.index('#define EXP_VALUE(x) longExpTable[x]')
        tail=s[i:]
        if tail.count('longExpTable[level]')!=3:
            raise ValueError(f"{path}: changed OPL lookup sites")
        s=s[:i]+tail.replace('sizeof(longExpTable)/sizeof(longExpTable[0])','EXP_COUNT').replace(
            'longExpTable[level]','EXP_VALUE(level)')
        for symbol in ('logsinrom[512]','waveMult[4][4]'):
            replace(symbol+' =',symbol+"""
#ifdef DOOM_LINK
__attribute__((section(".text.fast.opl")))
#endif
=""")
    if name in ("extMemory.h", "doom_iwad.c"):
        s = s.replace("flash_fs_raw_read_bytes_direct", "flash_fs_raw_read_bytes")
    if name == "doom_iwad.c":
        s='#include "packed_game.h"\n'+s
        replace("    if (!fat12_mapped) {\n        return flash_fs_raw_read_bytes(",
                "    if (!fat12_mapped) {\n        if (packed_active()) return packed_read(offset,dest,length);\n        return flash_fs_raw_read_bytes(")
        replace('#pragma GCC optimize ("-O0")', '')
    if name == "i_memory.h":
        replace("(512 * 1024)", "(510 * 1024)")
    if name == "w_wad.c":
        for sig, guard in [
                ("flashErasePage(uint32_t *pageAddress)", "pageAddress, FLASH_BLOCK_SIZE"),
                ("programFlashWord(uint32_t *address, uint32_t word)", "address, 4"),
                ("storeWordToFlash(uint32_t *dest, uint32_t word, uint8_t flashRegion, boolean isHeader)", "dest, 4")]:
            replace(sig+"\n{", sig+"\n{\n    game_cache_guard((uint32_t)"+guard+");")
        replace("    uint32_t *s = buffer;", "    game_cache_guard((uint32_t)address, size);\n    uint32_t *s = buffer;")
    if name in ("i_main.c", "w_wad.c", "d_main.c"):
        s = s.replace('#include "font.h"', '')
        s = re.sub(r'font_draw_string\((.*), &font_\w+\);', r'lcd_draw_string(\1);', s)
    if name == "i_video.c":
        replace("uint8_t doom_framebuffer[", "_Alignas(4) uint8_t doom_framebuffer[")
        span("static bool button_is_pressed", "    uint16_t keys_changed",
             "void I_StartTic(void)\n{\n    static uint16_t oldGameKeyState;\n"
             "    uint16_t gameKeyState = game_buttons(_g->menuactive);\n")
        replace("    lcd_set_window(0, 0, LCD_WIDTH, output_rows);","""    gpu_profile(8);
    lcd_set_window(0, 0, LCD_WIDTH, output_rows);
#ifdef DOOM_GPU
    if (gpu_present(doom_framebuffer,_g->current_palette,output_rows)) {
        gpu_profile(0);
        game_video();
        return;
    }
#endif""")
        tail = "    }\n}\n\n//\n// I_SetPalette"
        replace(tail,"    }\n    gpu_profile(0);\n    game_video();\n}\n\n//\n// I_SetPalette")
    if name == "i_main.c":
        span("    uint32_t time = I_GetTimeMicrosecs();", "void I_Init(void)",
             "    return game_time();\n}\n\n")
        span("    lcd_clear(COLOR_RED);", "    for (;;) {", "    game_fail(buffer);\n")
    if name == "d_client.c":
        s = s.replace("#ifdef HAS_NETWORK", "#if HAS_NETWORK")
    if name == "d_main.c":
        # A title patch read from SPI every tick starves the audio mixer.
        # Only the idle title owns the whole framebuffer between frames.
        replace("    boolean viewactive = false;", """    boolean viewactive = false;
    static boolean clean_title;
    boolean idle = _g->gamestate == GS_DEMOSCREEN && _g->pagelump &&
                   !_g->menuactive && !_g->messageToPrint && !_g->paused;
    if (idle && clean_title) return;
    clean_title = idle;""")
        replace("static void D_Display(void)\n{", "static __attribute__((noinline)) void D_Display(void)\n{")
        replace("             if (!nosfxparm)\n                 updateSound();",
                "             gpu_profile(1);\n             if (!nosfxparm)\n                 updateSound();\n             gpu_profile(2);")
        replace("        D_Display();", "        gpu_profile(3);\n        game_frame();\n        D_Display();")
        replace("            R_RenderPlayerView(&_g->players[_g->displayplayer]);",
                "        {\n            gpu_profile(4);\n            gpu_begin();\n            R_RenderPlayerView(&_g->players[_g->displayplayer]);\n"
                "            gpu_sync();\n            gpu_profile(7);\n            game_double(_g->screens[0].data);\n        }")
    if name == "p_setup.c":
        # The level cache is shared with geometry and flats. Keep the
        # engine's original fit checks and reservations. Reuse its flags
        # as saturating scores once the animation and switch pass is done.
        order = """    for (int i = 0; i < _g->numtextures; i++)
    {
        if (texMustBeLoaded[i])
        {
            R_GetTexture(i, true, &size);
        }
    }"""
        replace(order, """#ifdef DOOM_LINK
    // Count each use plus one point per 128 units of wall length.
    // Long walls cover many columns even with very few sidedefs.
    for (int j=0; j<_g->numlines; ++j) {
        const line_t *line=_g->lines+j;
        int dx=line->dx/FRACUNIT, dy=line->dy/FRACUNIT;
        unsigned weight=1+((dx<0?-dx:dx)+(dy<0?-dy:dy))/128;
        for (int k=0; k<2; ++k) {
            unsigned index=line->sidenum[k];
            if(index>=(unsigned)_g->numsides) continue;
            const side_t *side=_g->sides+index;
            int ids[3]={side->midtexture,side->toptexture,side->bottomtexture};
            for(int p=0; p<3; ++p) {
                int id=ids[p];
                if(id>0 && id<_g->numtextures && texMustBeLoaded[id]) {
                    unsigned score=texMustBeLoaded[id]+weight;
                    texMustBeLoaded[id]=score<255 ? score : 255;
                }
            }
        }
    }
    for (;;) {
        int best=-1;
        for(int j=0; j<_g->numtextures; ++j)
            if(texMustBeLoaded[j] && (best<0 || texMustBeLoaded[j]>texMustBeLoaded[best]))
                best=j;
        if(best<0) break;
        texMustBeLoaded[best]=0;
        R_GetTexture(best,true,&size);
    }
#else
""" + order + "\n#endif")
    if name == "r_fast_stuff.c":
        # A converted texture has exactly one patch. Its descriptor and
        # the immutable colormap base live in slow flash. Snapshot them
        # once per segment instead of rereading them for every column.
        mid = "      const texture_t *tex = R_GetOrLoadTexture(midtexture);"
        replace("\n"+mid, """
#ifdef DOOM_LINK
      const texture_t middle = *R_GetOrLoadTexture(midtexture);
      const texture_t *tex = &middle;
#else
""" + mid + "\n#endif")
        tiers = "        texture_t *toptex = toptex, *bottex = bottex;"
        replace(tiers, """#ifdef DOOM_LINK
        texture_t upper={0}, lower={0};
#endif
""" + tiers)
        for side, local, tex in [('top','upper','top'),('bot','lower','bottom')]:
            orig = f"            {side}tex = (texture_t*) R_GetOrLoadTexture({tex}texture);"
            replace(orig, f"""#ifdef DOOM_LINK
            {local} = *R_GetOrLoadTexture({tex}texture);
            {side}tex = &{local};
#else
{orig}
#endif""")
        anchor = "    fixed_t texturecolumn = 0;   // shut up compiler warning"
        replace(anchor, anchor+"""
#ifdef DOOM_LINK
    byte *const wall_light = p_wad_immutable_flash_data->colormaps;
#endif""")
        for target in ('dcvars.colormap', 'nextColorMap'):
            rhs = '256 * scalelight[walllights][index];'
            orig = f"                {target} = p_wad_immutable_flash_data->colormaps + {rhs}"
            replace("\n"+orig, f"""
#ifdef DOOM_LINK
                {target} = wall_light + {rhs}
#else
{orig}
#endif""")
        head = "static void R_DrawColumn(const draw_column_vars_t *dcvars)\n{"
        replace(head,head+"\n    if (low_detail && (dcvars->x & 1)) return;")
        replace("    R_DrawPlanes();","    gpu_sync();\n    gpu_profile(5);\n    R_DrawPlanes();")
        replace("    R_DrawMasked();","    gpu_sync();\n    gpu_profile(6);\n    R_DrawMasked();")
        next_column = "            nextColumnDataPtr = R_GetSinglePatchTextureColumnNonBlocking (tex, texturecolumn, &columnBuffer[bufferNumber], &dmaOperation, 1);"
        replace(next_column, "#ifdef DOOM_GPU\n            wad_prefetch();\n#endif\n"+next_column)
        replace("          dcvars.source = nextColumnDataPtr;", """#ifdef DOOM_GPU
          if (!wad_finish_column()) game_fail("Texture DMA");
#endif
          dcvars.source = nextColumnDataPtr;""")
        # The sprite loops alternate two buffers. Start loading the next
        # post before drawing the current one and fence before the swap.
        for spacing in ('1 -bufferNumber', '1 - bufferNumber'):
            read = ('column[1 - bufferNumber] = getColumnDataNonBlocking(patch, colindex, '
                    '&columnBuffer[' + spacing + ']);')
            replace(read, '\n#ifdef DOOM_LINK\n                wad_prefetch();\n#endif\n                '+read)
        swap = 'bufferNumber = 1 - bufferNumber;'
        i = s.index('FASTFUN static void R_DrawVisSprite(')
        j = s.index('FASTFUN static inline column_t* R_GetColumn(',i)
        if s[i:j].count(swap) != 2:
            raise ValueError('unexpected sprite buffer swaps')
        s=s[:i]+s[i:j].replace(swap,'\n#ifdef DOOM_LINK\n                if (!wad_finish_column()) game_fail("Sprite DMA");\n#endif\n                '+swap)+s[j:]
        # Optimize both column and span lighting. Keep the CPU-only
        # integration identical to the original single-map path.
        for var in ("dcvars","dsvars"):
            old=f"#if CACHE_ALL_COLORMAP_TO_RAM\n    colormap = {var}->colormap;"
            if s.count(old)!=(2 if var=="dcvars" else 1):
                raise ValueError("unexpected colormap sites")
            s=s.replace(old,f"#ifdef DOOM_GPU\n    colormap = gpu_light({var}->colormap);\n#elif CACHE_ALL_COLORMAP_TO_RAM\n    colormap = {var}->colormap;")
        replace("            planeheight = D_abs", """#ifdef DOOM_LINK
            current_flat_lump=_g->firstflat + flattranslation[pl->picnum] + pl->picnum;
            // A sliver behind a door can cost more to stage than to
            // draw directly. Stop counting once copying is worthwhile.
            unsigned visible=0;
            for (int col=pl->minx;col<=getVisplaneMaxx(pl) && visible<512;col++) {
                unsigned t=pl->top[col], b=pl->bottom[col];
                if (t!=255 && b>=t) visible+=b-t+1;
            }
            if (visible>=512) dsvars.source = gpu_flat_copy(dsvars.source);
#elif defined(DOOM_GPU)
            dsvars.source = gpu_flat_copy(dsvars.source);
#endif
            planeheight = D_abs""")
        # Pass actual post/texture lengths. No pointer to a temporary
        # column or its cached light table survives the next draw call.
        helper = """
#ifdef DOOM_LINK
static int current_flat_lump;
unsigned game_flat_offset(void)
{
    filelump_t f;
    getFileLumpByNum(current_flat_lump,&f);
    return f.size==4096 ? (unsigned)f.filepos : 0;
}
#endif
static __attribute__((noinline,noclone)) void gpu_column(const draw_column_vars_t *v, unsigned length, int post)
{
#ifdef DOOM_GPU
    if (low_detail && (v->x&1)) return;
    int count=v->yh-v->yl+1;
    if (count<=0) return;
    unsigned step=(unsigned)v->iscale<<COLEXTRABITS;
    unsigned pos=((unsigned)v->texturemid+(unsigned)(v->yl-centery)*v->iscale)<<COLEXTRABITS;
    byte *dst=(byte *)drawvars.byte_topleft + ScreenYToOffset(v->yl) + v->x;
    const byte *light=gpu_light(v->colormap);
    // Rounding can put the first sprite sample just below zero or
    // the last wall sample one past a short column. Never fetch the
    // neighbouring column or the uninitialized tail of the DMA buffer.
    if (!length) return;
    if (length<128 && (uint64_t)pos+(uint64_t)(count-1)*step >= ((uint64_t)length<<25)) {
        gpu_sync();
        for (int i=0;i<count;i++,pos+=step) {
            unsigned index=pos>>25;
            if(index>=length) index=index==127 ? 0 : length-1;
            dst[320*i]=light[v->source[index]];
        }
        return;
    }
    if (gpu_draw(post?GPU_POST:GPU_WALL,dst,v->source,light,count,pos,step,length)) return;
    // Read aligned words, even for the common 133-byte patch stride.
    // Copy only the words intersecting the visible range when it never wraps.
    uintptr_t addr=(uintptr_t)v->source;
    uint32_t copy[33];
#ifdef DOOM_LINK
    const byte *src=v->source;
#endif
#ifdef DOOM_LINK
    // At high magnification even a short run reuses a flash word.
    int stage=count>=16 || (count>=5 && step<(2u<<25));
#else
    int stage=count>=16;
#endif
    if (stage && addr>=0x08080000 && addr<=0x080ff780) {
        unsigned bias=addr&3;
        const uint32_t *from=(const uint32_t *)(addr-bias);
        uint64_t last=(uint64_t)pos+(uint64_t)(count-1)*step;
        unsigned first=last>UINT32_MAX ? 0 : (bias+(pos>>25))/4;
        unsigned end=last>UINT32_MAX ? (bias+131)/4 : (bias+(last>>25))/4+1;
        for(unsigned j=first;j<end;j++) copy[j]=from[j];
#ifdef DOOM_LINK
        src=(const byte *)copy+bias;
#else
        draw_column_vars_t local=*v;
        local.source=(const byte *)copy+bias;
        local.colormap=light;
        R_DrawColumn(&local);
        gpu_local_end();
        return;
#endif
    }
#ifdef DOOM_LINK
    // Reuse the exact DDA state and light lookup offered to the GPU.
    // Interleave independent loads to hide Cortex-M4 load/use stalls.
    while (count>=4) {
        unsigned a=src[pos>>25]; pos+=step;
        unsigned b=src[pos>>25]; pos+=step;
        unsigned c=src[pos>>25]; pos+=step;
        unsigned d=src[pos>>25]; pos+=step;
        dst[0]=light[a]; dst[320]=light[b];
        dst[640]=light[c]; dst[960]=light[d];
        count-=4;
        if (count) dst+=1280;
    }
    for (int i=0;i<count;i++,pos+=step) dst[320*i]=light[src[pos>>25]];
    gpu_local_end();
    return;
#endif
#endif
    R_DrawColumn(v);
#ifdef DOOM_GPU
    gpu_local_end();
#endif
}
"""
        marker = "FASTFUN static inline void R_DrawMaskedColumn("
        replace(marker,helper+marker)
        replace("                colfunc(dcvars);","""                if (colfunc==R_DrawColumn)
                    gpu_column(dcvars,column->length,1);
                else { gpu_sync(); colfunc(dcvars); }""")
        replace("\n          R_DrawColumn(&dcvars);","\n          gpu_column(&dcvars,tex->height,0);")
        for which, tex in (("top","toptex"),("bot","bottex")):
            old=f"R_DrawColumn(&{which}Dcvars);"
            if s.count(old)!=3:
                raise ValueError(old)
            s=s.replace(old,f"gpu_column(&{which}Dcvars,{tex}->height,0);")
        replace("                    R_DrawColumn(&dcvars);","                    gpu_sync();\n                    R_DrawColumn(&dcvars);")
        replace("    unsigned int position = dsvars->position;","""    unsigned int position = dsvars->position;
#ifdef DOOM_GPU
    if (gpu_draw(GPU_FLAT,(byte*)dest,source,colormap,count,position,step,4096)) return;
#endif""")
        replace("            draw_span_vars_t dsvars;","""#ifdef DOOM_GPU
            gpu_plane();
#endif
            draw_span_vars_t dsvars;""")
        replace("    }\n}\n\nFASTFUN static void R_MapPlane(", """    }
#ifdef DOOM_GPU
    gpu_local_end();
#endif
}

FASTFUN static void R_MapPlane(""")
    if name == "pwm_audio.h":
        # The measured E1M1 frame tail exceeds the original 93 ms ring.
        replace("#define PWM_AUDIO_BUFFER_SIZE 1024U", "#define PWM_AUDIO_BUFFER_SIZE 2048U")
    if name == "i_audio.c":
        replace("    uint8_t volume;\n} doom_sound_channel_t;",
                "    uint8_t volume, started;\n} doom_sound_channel_t;")
        # UINT32_MAX is a valid start count when the PWM counter wraps.
        replace("sound_channels[channel].last_sample_count = UINT32_MAX;",
                "sound_channels[channel].started = 0;")
        replace("static uint8_t sound_mix_logs;", "static uint8_t music_cached;")
        replace("    sound_mix_logs = 0;", "    music_cached = 0;")
        replace("void updateSound(void)\n{", '#include "audio_refill.h"\n\nvoid updateSound(void)\n{')
        replace("    uint32_t current = current_count & AUDIO_BUFFER_MASK;",
                "    game_audio(current_count);\n    uint32_t current = current_count & AUDIO_BUFFER_MASK;")
        replace("    uint32_t start_count = current_count + DOOM_AUDIO_DELAY;\n", "")
        replace("""    for (uint32_t n = 0; n < fill_count; ++n) {
        output[(start + n) & AUDIO_BUFFER_MASK] = PWM_AUDIO_SILENCE;
    }""", """    union {
        int32_t render[MUSIC_RENDER_CHUNK];
        int16_t sum[MIX_BLOCK];
    } scratch;
    mix_stats_t *stats = game_mix_stats();
    int music = 0;""")
        replace("            int32_t music_scratch[MUSIC_RENDER_CHUNK];",
                "            int32_t *music_scratch = scratch.render;\n"
                "            if (stats) stats->music_samples += music_count;")
        replace("                    if (value < -32768) value = -32768;",
                "                    if (stats && (value < -32768 || value > 32767)) ++stats->music_clips;\n"
                "                    if (value < -32768) value = -32768;")
        span("        for (uint32_t n = 0; n < fill_count; ++n) {\n"
             "            uint32_t dst = (start + n) & AUDIO_BUFFER_MASK;",
             "void I_InitMusic(void)", """        music = music_cached = 1;
    } else {
        if (music_cached) memset(music_buffer, 0, sizeof(music_buffer));
        music_cached = 0;
        last_music_index = (uint16_t)current;
    }
#endif
    mix_refill(output, current_count, fill_count, scratch.sum, music, stats);
}

""")
    if name == "m_menu.c":
        replace("    M_SetupNextMenu(&LoadDef);\n    M_ReadSaveStrings();",
                "    M_ClearMenus();\n    game_action(3);")
        replace("    M_SetupNextMenu(&SaveDef);\n    M_ReadSaveStrings();",
                "    M_ClearMenus();\n    game_action(2);")
        replace('"M_ARUN"', '""')
        replace('2,"M_GAMMA"', '1,"M_DETAIL"')
        replace("    M_DrawThermo(OptionsDef.x + 158, OptionsDef.y + LINEHEIGHT * gamma + 2, 5, _g->gamma);",
                '    M_WriteText(OptionsDef.x, OptionsDef.y+LINEHEIGHT*alwaysrun,"AUTORUN");\n'
                '    V_DrawNamePatch(OptionsDef.x+146, OptionsDef.y+LINEHEIGHT*gamma,0,'
                'low_detail?"M_GDLOW":"M_GDHIGH", CR_DEFAULT, VPT_STRETCH);')
        span("void M_ChangeGamma(int choice)\n{","// End of Original Menus",
             "void M_ChangeGamma(int choice)\n{\n    low_detail=!low_detail;\n    G_SaveSettings();\n}\n")
    if name == "g_game.c":
        # Persist the engine's every-32nd-movement adjustment across cold loads.
        replace("    static int c;\n    if (!b || _g->longtics)", "    if (!b || _g->longtics)")
        replace("if (++c & 0x1f)", "if (++game_move_phase & 0x1f)")
        replace("speed = ((_g->gamekeydown >> key_use) & 1) ^ _g->alwaysRun;", "speed = _g->alwaysRun;")
        span("void G_UpdateSaveGameStrings()", "void G_DeferedInitNew(",
             "void G_UpdateSaveGameStrings(void) {}\n"
             "void G_LoadGame(int slot, boolean command) { game_action(3); }\n"
             "void G_DoLoadGame(void) { _g->gameaction=ga_nothing; game_action(3); }\n"
             "void G_SaveGame(int slot,const char *description) { game_action(2); }\n"
             "static void G_DoSaveGame(boolean menu) { _g->gameaction=ga_nothing; game_action(2); }\n"
             "void G_SaveSettings(void) { game_action(4); }\n"
             "void G_LoadSettings(void) { game_prefs(true); }\n")
        replace("    G_InitNew(_g->d_skill, _g->d_episode, _g->d_map);",
                "    G_InitNew(_g->d_skill, _g->d_episode, _g->d_map);\n    game_new();")
        replace("    if ((_g->paused & 2) ||", "    game_record();\n    if ((_g->paused & 2) ||")
    return ('#include "platform.h"\n#include "gpu.h"\n' if name.endswith('.c') else '') + s


def main():
    REPO.mkdir(exist_ok=True, parents=True)
    if not (REPO / ".git").exists():
        git("init", "-q")
        git("remote", "add", "origin", URL)
    if git("remote", "get-url", "origin").decode().strip() != URL:
        raise ValueError("Unexpected engine remote")
    if not (REPO / "firmware/src/doom/source/g_game.c").exists():
        git("config", "remote.origin.promisor", "true")
        git("config", "remote.origin.partialclonefilter", "blob:none")
        git("fetch", "--filter=blob:none", "--depth=1", "origin", PIN)
    paths = git("ls-tree", "-r", "--name-only", PIN, "firmware/src/doom",
                "firmware/src/drivers/pwm_audio.c", "firmware/src/drivers/pwm_audio.h",
                "LICENSE").decode().splitlines()
    paths = [p for p in paths if p.endswith((".c", ".h")) or p == "LICENSE"]
    git("checkout", PIN, "--", *paths)
    for rel in paths:
        src = REPO / rel
        dst = ROOT / rel.removeprefix("firmware/")
        dst.parent.mkdir(exist_ok=True, parents=True)
        data = src.read_bytes()
        if src.suffix:
            data = adapt(src, data.decode('latin1').replace('\r\n','\n')).encode('latin1')
        if not dst.exists() or dst.read_bytes() != data:
            dst.write_bytes(data)


if __name__ == "__main__":
    main()
