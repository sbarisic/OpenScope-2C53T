// Drive the actual serial top level, including both edges, header and drain.
// Replay native game state or a binary trace from the ARM guest emulator.
#include "Vgpu_test.h"
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <algorithm>
extern "C" {
#include "bench.h"
#ifdef GPU_INDEX_TEST
#include "index_wire.h"
#endif
}

static scene drawing;
static race track;
static island field;
static unsigned peak,frames,last_row;
static uint16_t surface[WIDTH],tex[TEX_WORDS];

static void fail(const char *what,unsigned index,unsigned got,unsigned expected)
{
    std::fprintf(stderr,"%s frame=%u row=%u index=%u got=%04x expected=%04x\n",
                 what,frames,last_row,index,got,expected);
    std::exit(1);
}

static unsigned shift(Vgpu_test& dut,unsigned value)
{
    unsigned rx=0;
    for (int bit=15;bit>=0;bit--) {
        dut.sclk=0;
        dut.si=(value>>bit)&1;
        dut.eval();
        rx=(rx<<1)|dut.so;
        dut.sclk=1;
        dut.eval();
    }
    return rx;
}

static void exchange(Vgpu_test& dut,const packet& line,unsigned tag,unsigned& prior,bool compare)
{
    last_row=tag&255;
    dut.csn=1;
    dut.eval();
    dut.csn=0;
    dut.eval();
    unsigned op=0x4704,flags=0,crc=line.check,count=320;
#ifdef GPU_INDEX_TEST
    static index_palette palette[2];
    static unsigned slot;
    static bool prior_ids,prior_material;
    const bool output_ids=compare && prior_ids;
    if (output_ids && index_fits(&line)) {
        op=0x4705;
        count=160;
        crc=index_crc(crc);
    } else if (output_ids) op=0x4706;
    bool material=false;
    if (last_row<240 && index_build(&line,&palette[slot])) {
        flags=0x8000;
        for (unsigned i=0;i<line.used;i+=4)
            if ((line.data[i]&0xfeff)==0x7000) {
                material=true;
                std::memcpy(palette[slot].rgb+128,tex+TEX_PALETTE,256);
            }
    }
#endif
    shift(dut,op);
    unsigned id=shift(dut,tag);
    unsigned ack=shift(dut,flags);
    unsigned echo=shift(dut,crc);
    if (id!=0x4751) fail("id",0,id,0x4751);
    if (prior && ack!=prior) fail("ack",0,ack,prior);
    if (echo!=(0x9800|tag)) fail("echo",0,echo,0x9800|tag);
    prior=0x800|tag;
    uint16_t wire[320];
    for (unsigned i=0;i<count;i++) wire[i]=shift(dut,line.data[i]);
#ifdef GPU_INDEX_TEST
    if (output_ids) {
        uint16_t decoded[320];
        // Reject reserved IDs even if stale palette data happens to match.
        for (unsigned x=0;x<320;x++) {
            unsigned token=(wire[x>>1]>>(x&1?0:8))&255;
            if ((token&127)>=79 && (token<128 || !prior_material))
                fail("reserved token",x,token,78);
        }
        index_expand(decoded,wire,&palette[slot^1]);
        std::memcpy(wire,decoded,sizeof wire);
    }
    prior_ids=flags!=0;
    prior_material=material;
    slot^=1;
#endif
    if (compare) for (unsigned i=0;i<320;i++)
        if (wire[i]!=surface[i]) fail("pixel",i,wire[i],surface[i]);
    if (!reference(&line,surface,tex)) fail("reference",0,0,1);
}

// Check every destination row even when the transport skips its twin.
// Use a second active list so omitted packets cannot alter the reference.
static void frame(Vgpu_test& dut,unsigned mode)
{
    bool compact=mode==ISLAND_FAST || scaled_race(mode);
    unsigned prior=0;
    packet line;
    if (upload_count(&drawing)) {
        for (unsigned i=0;i<upload_count(&drawing);i++) {
            texture_packet(&drawing,&line,i);
            exchange(dut,line,254-upload_count(&drawing)+i,prior,false);
        }
    }
    static scene full;
    static uint16_t full_tex[TEX_WORDS],row[WIDTH];
    if (compact) {
        full=drawing;
        std::memcpy(full_tex,tex,sizeof tex);
    }
    unsigned submitted=0;
    for (unsigned y=0;y<=HEIGHT;) {
        encode_line(&drawing,&line,y);
        if (drawing.skipped) fail("overflow",y,drawing.skipped,0);
        exchange(dut,line,((frames&7)<<8)|submitted++,prior,y!=0);
        unsigned copies=scaled_race(mode)?race_rows(mode,track.mode,y):
                        compact?voxel_rows(&field,y):1;
        if (compact && y<HEIGHT) {
            if (!copies || copies>2 || copies+y>HEIGHT) fail("copies",y,copies,1);
            for (unsigned i=0;i<copies;i++) {
                encode_line(&full,&line,y+i);
                if (full.skipped || !reference(&line,row,full_tex)) fail("unpacked",y+i,0,1);
                // Scaled race modes intentionally hold the sampled row.
                // The island repeats only identical rows.
                if (i && scaled_race(mode)) continue;
                for (unsigned x=0;x<WIDTH;x++)
                    if (surface[x]!=row[x]) fail("duplicate",WIDTH*(y+i)+x,surface[x],row[x]);
            }
        }
        y+=copies;
    }
    peak=std::max(peak,(unsigned)drawing.peak);
    frames++;
}

// Little-endian frames produced by test_gpu_target.py. Compare the
// emulated firmware's command stream with both the host pixel model
// and actual SPI return data, including the final row in every frame.
static int capture(const char *file)
{
    FILE *f=std::fopen(file,"rb");
    if (!f) return 2;
    static uint16_t expected[HEIGHT][WIDTH];
    Vgpu_test dut;
    dut.sclk=dut.csn=1;
    dut.si=0;
    dut.eval();
    unsigned packets=0;
    for (;frames<40;frames++) {
        uint32_t indexed;
        if (std::fread(expected,sizeof expected,1,f)!=1 ||
            std::fread(&indexed,sizeof indexed,1,f)!=1 || indexed!=(frames<24?18u:frames>=32?4u:0u)) return 2;
        unsigned prior=0;
        for (int y=-(int)indexed;y<=HEIGHT;y++) {
            packet p={};
            if (std::fread(&p.check,sizeof p.check,1,f)!=1 ||
                std::fread(p.data,sizeof p.data,1,f)!=1) return 2;
#ifdef GPU_INDEX_TEST
            // Captures omit the encoder counters. Recover the drain budget
            // from the last command and the number of cycles in each span.
            for (unsigned j=0;j<320;j+=4) if (unsigned a=p.data[j]) {
                p.used=j+4;
                if (a&0x8000) {
                    unsigned len=(p.data[j+1]&511)-(a&511)+1;
                    p.ready=j+4*((len+66)/64);
                }
            }
#endif
            unsigned tag=y<0?254+y:((frames&7)<<8)|y;
            exchange(dut,p,tag,prior,y>0);
            packets++;
            if (y>=0 && y<HEIGHT)
                for (int x=0;x<WIDTH;x++)
                    if (surface[x]!=expected[y][x]) fail("ARM pixel",x,surface[x],expected[y][x]);
        }
    }
    if (std::fgetc(f)!=EOF || !std::feof(f)) return 2;
    std::fclose(f);
    std::printf("PASS Thumb to SPI, %u packets, %u pixels\n",packets,frames*WIDTH*HEIGHT);
    return 0;
}

int main(int argc,char **argv)
{
    if (argc==3 && !std::strcmp(argv[1],"--capture")) return capture(argv[2]);
    if (argc!=4) {
        std::fprintf(stderr,"usage: gpu_replay cube|race[120|192|trial]|mesa[120|192|trial]|island|islandfast FIRST STEP\n");
        return 2;
    }
    const char *path=argv[1];
    bool mesa=!std::strncmp(path,"mesa",4);
    bool racing=mesa || !std::strncmp(path,"race",4);
    static ghost_bank laps;
    bool trial=racing && !std::strcmp(path+4,"trial");
    unsigned mode=CPU;
    if (racing) {
        if (!path[4] || trial) mode=RACE;
        else if (!std::strcmp(path+4,"120")) mode=RACE_120;
        else if (!std::strcmp(path+4,"192")) mode=RACE_192;
        else return 2;
    } else if (!std::strcmp(path,"islandfast")) mode=ISLAND_FAST;
    unsigned first=std::atoi(argv[2]),step=std::atoi(argv[3]);
    if (step==0 || step>10000 || first>10000) return 2;
    Vgpu_test dut;
    dut.sclk=dut.csn=1;
    dut.si=0;
    dut.eval();
    race_init(&track);
    track.course=mesa;
    if (trial) {
        track.ghosts=&laps;
        race_tick(&track,0,TRIAL);
    }
    voxel_begin(&field,1);
    unsigned terminal=0;
    for (unsigned tick=0;tick<10000;tick++) {
        bool draw=tick>=first && (tick-first)%step==0;
        if (!std::strcmp(path,"cube")) {
            if (tick>=210) break;
            if (draw) demo(&drawing,tick);
        } else if (racing) {
            // Lift on lap two to make the translucent pace car visible.
            unsigned control=trial && tick>=4010 && tick<4120?BRAKE:race_pilot(&track);
            if (tick) race_tick(&track,control,tick==1?PAUSE:0);
            if (trial) track.battery_warning=tick>=4020 && tick<4200;
            if (track.mode==FINISHED) { terminal=tick;draw=true; }
            if (draw) race_scene(&drawing,&track,tick);
        } else if (mode==ISLAND_FAST || !std::strcmp(path,"island")) {
            if (tick) voxel_tick(&field,voxel_pilot(&field),(tick-1)%72==0?PAUSE:0);
            if (field.done) { terminal=tick;draw=true; }
            if (draw) {
                voxel_prepare(&drawing,&field,frames!=0);
                while (field.next_column<VIEW_W) voxel_column(&field);
            }
        } else return 2;
        if (draw) {
            frame(dut,mode);
            if (frames%250==0) {
                std::printf("%s %u frames through tick %u\n",path,frames,tick);
                std::fflush(stdout);
            }
        }
        if (terminal) break;
    }
    if ((!terminal && std::strcmp(path,"cube")) || !frames) return 1;
    if (trial && (!track.best || laps.best[mesa].at[MARKS-1]!=track.best ||
                  track.passes || track.contacts)) return 1;
    dut.final();
    std::printf("PASS %s frames=%u pixels=%llu peak=%u finish=%u\n",path,
                frames,76800ull*frames,peak,terminal);
}
