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
    if name in ("extMemory.h", "doom_iwad.c"):
        s = s.replace("flash_fs_raw_read_bytes_direct", "flash_fs_raw_read_bytes")
    if name == "doom_iwad.c":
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
    if name == "r_fast_stuff.c":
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
        # Optimize both column and span lighting. Keep the CPU-only
        # integration identical to the original single-map path.
        for var in ("dcvars","dsvars"):
            old=f"#if CACHE_ALL_COLORMAP_TO_RAM\n    colormap = {var}->colormap;"
            if s.count(old)!=(2 if var=="dcvars" else 1):
                raise ValueError("unexpected colormap sites")
            s=s.replace(old,f"#ifdef DOOM_GPU\n    colormap = gpu_light({var}->colormap);\n#elif CACHE_ALL_COLORMAP_TO_RAM\n    colormap = {var}->colormap;")
        replace("            planeheight = D_abs", """#ifdef DOOM_GPU
            dsvars.source = gpu_flat_copy(dsvars.source);
#endif
            planeheight = D_abs""")
        # Pass actual post/texture lengths. No pointer to a temporary
        # column or its cached light table survives the next draw call.
        helper = """
static inline void gpu_column(const draw_column_vars_t *v, unsigned length, int post)
{
#ifdef DOOM_GPU
    if (low_detail && (v->x&1)) return;
    int count=v->yh-v->yl+1;
    if (count<=0) return;
    unsigned step=(unsigned)v->iscale<<COLEXTRABITS;
    unsigned pos=((unsigned)v->texturemid+(unsigned)(v->yl-centery)*v->iscale)<<COLEXTRABITS;
    byte *dst=(byte *)drawvars.byte_topleft + ScreenYToOffset(v->yl) + v->x;
    const byte *light=gpu_light(v->colormap);
    if (gpu_draw(post?GPU_POST:GPU_WALL,dst,v->source,light,count,pos,step,length)) return;
    if (count>=48 && length>=128 && (uintptr_t)v->source>=0x08080000 &&
        (uintptr_t)v->source<=0x080ff780) {
        byte copy[128] __attribute__((aligned(4)));
        memcpy(copy,v->source,128);
        draw_column_vars_t local=*v;
        local.source=copy;
        local.colormap=light;
        R_DrawColumn(&local);
        gpu_local_end();
        return;
    }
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
        replace("    uint32_t current = current_count & AUDIO_BUFFER_MASK;",
                "    game_audio(current_count);\n    uint32_t current = current_count & AUDIO_BUFFER_MASK;")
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
