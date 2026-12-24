#ifdef DOOM_GPU
#include "gpu.h"
#include "gpu_bus.h"
#ifdef DOOM_LINK
#include "packed_game.h"
extern unsigned game_flat_offset(void);
#endif
#include <stdio.h>
#include <string.h>

/* One owner, one DMA transaction. A copied column outlives the engine's
 * alternating buffers. Flats remain pinned until the next plane. */
static struct {
    uint8_t *dst;
    const uint8_t *tex,*light;
    uint32_t pos,step,start;
    unsigned n,kind;
} pending;
static uint8_t maps[8][256], columns[8][128];
static unsigned map_count, next_map, col_count, next_col;
static const uint8_t *map_tags[8];
static uint8_t column_length[8];
static bool resident[8];

// Share the MCU light cache with the accelerator. Only immutable WAD
// addresses get tags. A pending transfer might still need the old map.
const uint8_t *gpu_light(const uint8_t *map)
{
    if ((uintptr_t)map<0x08080000 || (uintptr_t)map>0x080ff700) return map;
    for (unsigned i=0;i<map_count;i++) if (map_tags[i]==map) return maps[i];
    gpu_sync();
    unsigned m=next_map++&7;
    memcpy(maps[m],map,256);
    map_tags[m]=map;
    resident[m]=false;
    if (map_count<8) map_count++;
    return maps[m];
}
static const uint8_t *flat;
static unsigned mode=1, ready, pixels[3], local[3], replayed, rejected, allowance;
static unsigned cost[3][4], gap[3][4], cpu_cost[3][4], last_end, last_kind, last_bucket;
static unsigned sample_start, frame_start, calibrated, pilots, last_gpu[3][4];
#ifdef DOOM_LINK
// Re-evaluate the cost of rejected work once per short run of similar
// primitives. Do not suppress a pilot, a chain, or a cache-hot winner.
static uint8_t defer[3][4];
#endif
static unsigned bucket(unsigned n) { return n<32?0:n<80?1:n<144?2:3; }

void gpu_boot(void)
{
    gpu_lcd_init();
    gpu_error=gpu_bus_init();
    ready=!gpu_error;
}

#ifdef DOOM_LINK
// Exercise the exact fallback path from an idle title without persisting
// a clock preference. A normal boot always retries the primary image.
bool gpu_test_slow(void)
{
    if(!ready || gpu_rate!=100 || pending.n) return false;
    gpu_request_slow(99);
    return true;
}
#endif

static unsigned sample(unsigned k,uint32_t p)
{
    return k==GPU_FLAT ? (((p>>4)&4032)|(p>>26)) : (p>>25);
}
static void retire(unsigned reason)
{
    ready=0;
    if (!gpu_error) gpu_error=reason;
    flat=NULL;
    map_count=col_count=0;
}
static void update(unsigned *value,unsigned t)
{
    *value=*value ? (*value*7+t)/8 : t;
}

// Measure actual fallback work separately from following geometry.
// A calibration sample is taken only once per eligible class at startup.
// Never force a share of subsequent frames through the FPGA.
void gpu_local_end(void)
{
    if (!sample_start) return;
    unsigned now=gpu_cycles(),elapsed=now-sample_start;
    if (elapsed<240000) update(&cpu_cost[last_kind][last_bucket],elapsed);
    sample_start=0;
    last_end=now;
}

static void finish(const uint8_t *out,unsigned before)
{
    unsigned n=pending.n,k=pending.kind,stride=k==GPU_FLAT?1:320;
    uint32_t p=pending.pos;
    // In diagnostic mode independently validate every returned palette
    // index, before touching the destination, including masked runs.
    if (out && mode==2) {
        for (unsigned i=0;i<n;i++,p+=pending.step)
            if (out[i]!=pending.light[pending.tex[sample(k,p)]]) {
                out=NULL;
                break;
            }
    }
    if (out) {
        for (unsigned i=0;i<n;i++) pending.dst[i*stride]=out[i];
        pixels[k]+=n;
        // Exclude the gap occupied by useful MCU work from measured
        // service time. Include the DMA interval at its wire minimum.
        unsigned finish=gpu_cycles();
        if (mode==1) {
            unsigned wire=(n+18)*1920/gpu_mhz;
            unsigned elapsed=finish-pending.start;
            unsigned overlap=before-pending.start;
            if (overlap>wire) elapsed-=overlap-wire;
            if (elapsed<240000) update(&cost[k][bucket(n)],elapsed);
        }
    } else {
        retire(8);
        replayed++;
        p=pending.pos;
        for (unsigned i=0;i<n;i++,p+=pending.step)
            pending.dst[i*stride]=pending.light[pending.tex[sample(k,p)]];
    }
    pending.n=0;
}

void gpu_sync(void)
{
    if (!pending.n) return;
    unsigned start=gpu_cycles();
    finish(gpu_receive(),start);
}

// At most one outstanding result. A new accepted request takes ownership
// only after the preceding reply has been validated and scattered. On a
// bad reply the preceding draw is replayed, the new one runs locally.
static bool issue(uint8_t op,unsigned slot,uint32_t p,uint32_t step,const uint8_t *src,unsigned n)
{
#ifdef DOOM_LINK
    if(pending.n) {
        unsigned start=gpu_cycles();
        const uint8_t *previous=gpu_pair(op,slot,p,step,src,n);
        finish(previous,start);
        return ready!=0;
    }
#endif
    return gpu_send(op,slot,p,step,src,n);
}

void gpu_begin(void)
{
    gpu_sync();
    frame_start=gpu_cycles();
    allowance=60000; // 0.25 ms maximum forecast bias at 240 MHz
    last_end=0;
    flat=NULL;
}
void gpu_plane(void)
{
    gpu_sync();
    flat=NULL;
}

static bool load(unsigned op,unsigned slot,const uint8_t *src,unsigned n)
{
    if (issue(op,slot,0,0,src,n) && gpu_receive()) return true;
    retire(9);
    return false;
}

#ifdef DOOM_LINK
// Keep the full scheduler's register saves and stack frame off the
// frequent early exits for short draws and recently measured misses.
__attribute__((noinline,noclone))
#endif
static bool try_draw(unsigned k,uint8_t *dst,const uint8_t *src,const uint8_t *map,
              unsigned n,uint32_t p,uint32_t step,unsigned available)
{
#ifndef DOOM_LINK
    gpu_sync();
#endif
    sample_start=0;
    if (!ready || !mode || !n || n>(k==GPU_FLAT?320:168)) return false;
    // Short draws cannot amortize a packet, even with full bus overlap.
    if (mode==1 && n<45) { local[k]+=n; return false; }
    unsigned start=gpu_cycles(), b=bucket(n);
    if (last_end) {
        unsigned elapsed=start-last_end;
        if (elapsed<240000) update(&gap[last_kind][last_bucket],elapsed);
    }
    last_kind=k; last_bucket=b; last_end=0;
    local[k]+=n;
    bool plane=k==GPU_FLAT;
    unsigned length=plane?4096:(available>128?128:available);
    if (!length) return false;
    if (length<128) {
        uint32_t q=p;
        for (unsigned i=0;i<n;i++,q+=step)
            if (sample(k,q)>=length) { rejected++; return false; }
    }
    // SPI3 needs 32 cycles/byte at /2, versus the MCU's tight assembly
    // loop. A draw can win only by hiding traffic behind other work.
    // Charge synchronous misses fully. Diagnostic mode bypasses this test.
    unsigned cpu=cpu_cost[k][b];
    if (!cpu) cpu=n*(plane?13:10)+60;
    unsigned wire=1920/gpu_mhz;
    unsigned floor=wire*(n+18);
#ifdef DOOM_LINK
    // Optimistic lower bound. After the first sample, charge the observed
    // total including polling, overlap, and validation, even for flat runs.
    floor=wire*(28+(n+7)/8+1);
#endif
    unsigned setup=360+5*n;
    unsigned overlap=gap[k][b];
    if (overlap>floor) overlap=floor;
    unsigned elapsed=start-frame_start;
    bool learn=mode==1 && !(calibrated&(1u<<k)) && n>=80 &&
               elapsed<4800000 && gpu_mhz==60;
    if (mode==1 && !learn && (elapsed>6500000 ||
        setup+floor-overlap>cpu+cpu/50)) {
        sample_start=gpu_cycles();
        return false;
    }

    unsigned m=0,c=0;
    while (m<map_count && maps[m]!=map && memcmp(maps[m],map,256)) m++;
    if (!plane)
        while (c<col_count && (column_length[c]<length || memcmp(columns[c],src,length))) c++;
    unsigned missed=(m==map_count || !resident[m]?274:0)+(plane?(flat!=src?4384:0):(c==col_count?length+18:0));
    if (mode==1 && !learn) {
        unsigned measured=cost[k][b];
        unsigned estimate=measured?measured:floor+setup;
        unsigned predicted=wire*missed+setup;
        if (estimate>overlap+setup) predicted+=estimate-overlap-setup;
        unsigned margin=last_gpu[k][b]?cpu/50:cpu/100;
        if (predicted>cpu && (predicted-cpu>margin || predicted-cpu>allowance)) {
            last_gpu[k][b]=0;
            sample_start=gpu_cycles();
            return false;
        }
        if (predicted>cpu) allowance-=predicted-cpu;
    }
    if (m==map_count) {
        m=next_map++&7;
        if(pending.n && pending.light==maps[m]) gpu_sync();
        if(!ready) return false;
        map_tags[m]=NULL;
        resident[m]=false;
        memcpy(maps[m],map,256);
        if (map_count<8) map_count++;
    }
    if (!resident[m]) {
        if (!load(LIGHT,m*256,maps[m],256)) return false;
        resident[m]=true;
    }
    if (plane && flat!=src) {
        col_count=next_col=0;
#ifdef DOOM_LINK
        unsigned position=packed_active()?game_flat_offset():0;
#endif
        for (unsigned i=0;i<4096;i+=256) {
#ifdef DOOM_LINK
            packed_flat(position?position+i:0);
#endif
            if (!load(TEXTURE,i,src+i,256)) return false;
        }
        flat=src;
    } else if (!plane && c==col_count) {
        flat=NULL;
        c=next_col++&7;
        if(pending.n && pending.tex==columns[c]) gpu_sync();
        if(!ready) return false;
        // A short sprite post only uploads its valid prefix. The length
        // tag prevents later longer columns from matching a stale tail.
        memcpy(columns[c],src,length);
        if (!load(TEXTURE,c*128,columns[c],length)) return false;
        column_length[c]=length;
        if (col_count<8) col_count++;
    }
    if (learn) { calibrated|=1u<<k; pilots++; }
    last_gpu[k][b]=1;
    start=gpu_cycles();
    if (!issue(plane?SPAN:COLUMN,(m<<12)|(c<<7),p,step,NULL,n)) {
        retire(10);
        return false;
    }
    pending.dst=dst; pending.tex=plane?flat:columns[c]; pending.light=maps[m];
    pending.pos=p; pending.step=step; pending.n=n; pending.kind=k; pending.start=start;
    local[k]-=n;
    return true;
}
bool gpu_draw(unsigned k,uint8_t *dst,const uint8_t *src,const uint8_t *map,
              unsigned n,uint32_t p,uint32_t step,unsigned available)
{
#ifdef DOOM_LINK
    unsigned b=bucket(n);
    if(!pending.n && mode==1 && ready && n && n<=(k==GPU_FLAT?320u:168u)) {
        if(n<45 || (defer[k][b] && (calibrated&(1u<<k)))) {
            if(n>=45) defer[k][b]--;
            local[k]+=n;
            sample_start=last_end=0;
            return false;
        }
    }
#endif
    if(try_draw(k,dst,src,map,n,p,step,available)) return true;
#ifdef DOOM_LINK
    if(sample_start && mode==1 && (calibrated&(1u<<k))) defer[k][b]=15;
#endif
    gpu_sync();
    if(sample_start) sample_start=gpu_cycles();
    return false;
}
void gpu_mode(unsigned m)
{
    gpu_sync();
    mode=m;
#ifdef DOOM_LINK
    gpu_overlap=gpu_forwarded=gpu_pairs=gpu_saved=gpu_polls=calibrated=0;
    memset(defer,0,sizeof defer);
    memset(cost,0,sizeof cost);
    memset(cpu_cost,0,sizeof cpu_cost);
    memset(gap,0,sizeof gap);
    memset(last_gpu,0,sizeof last_gpu);
#endif
    gpu_bytes=gpu_wait=replayed=rejected=pilots=0;
    memset(pixels,0,sizeof pixels);
    memset(local,0,sizeof local);
}
void gpu_report(char *msg,unsigned len)
{
    snprintf(msg,len,"gpu=%u mode=%u err=%u mhz=%u wall=%u flat=%u post=%u cpu=%u bytes=%u wait=%u replay=%u skip=%u pilots=%u\r\n",
        ready,mode,gpu_error,gpu_mhz,pixels[0],pixels[1],pixels[2],local[0]+local[1]+local[2],
        gpu_bytes,gpu_wait,replayed,rejected,pilots);
}

// Exclusive phase totals with synchronous SPI2 waits subtracted. These
// windows start and finish at the final LCD write. Wrap-safe deltas.
static unsigned mark, flash_mark, totals[9];
static unsigned section;
static bool profiling;

void gpu_profile(unsigned next)
{
    if (!profiling) return;
    unsigned now=gpu_cycles();
    totals[section]+=now-mark-(wad_cycles-flash_mark);
    mark=now;
    flash_mark=wad_cycles;
    section=next;
}
void gpu_profile_start(void)
{
#ifdef DOOM_LINK
    gpu_sync();
    gpu_overlap=gpu_forwarded=gpu_pairs=gpu_saved=gpu_polls=gpu_bytes=gpu_wait=replayed=rejected=pilots=0;
    memset(pixels,0,sizeof pixels);
    memset(local,0,sizeof local);
#endif
    memset(totals,0,sizeof totals);
    mark=gpu_cycles();
    flash_mark=wad_cycles;
    section=0;
    profiling=true;
}
void gpu_profile_stop(void)
{
    gpu_profile(0);
    profiling=false;
}
void gpu_profile_report(char *msg,unsigned len)
{
    snprintf(msg,len,"other=%u sound=%u sim=%u service=%u walls=%u planes=%u masked=%u hud=%u lcd=%u\r\n",
             totals[0],totals[1],totals[2],totals[3],totals[4],totals[5],totals[6],totals[7],totals[8]);
}
#endif
