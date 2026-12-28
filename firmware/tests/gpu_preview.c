// Portable replay and optional Win32 window. No serial or flash access.
// Exercise the same triangle encoder and pixel interpreter as the guest.
#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#endif
#include "bench.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <assert.h>

static scene canvas;
static secondary field;
static race track;
static uint16_t screen_pixels[HEIGHT][WIDTH],tex[TEX_WORDS];
static unsigned mode,steps,frame_id,peak,density=RACE;

#include "gpu_preview_audio.h"

static void reset(unsigned game)
{
    running=false;
    mode=game;
    frame_id=steps=peak=0;
    race_init(&track);
    track.detail=density==RACE?0:density==RACE_192?1:2;
#ifdef GPU_RALLY
    city_begin(&field);
#else
    voxel_begin(&field,1);
#endif
}

static void advance(unsigned held,unsigned press)
{
#ifdef GPU_RALLY
    if(mode==1)race_tick(&track,held,press);
    if(mode==2)city_tick(&field,held,press);
    sound_tick(0,0,0);
    field.gunshot=false;
#else
    unsigned gems=field.found,stock=field.blocks;
    float vy=field.vy;
    if (mode==1) race_tick(&track,held,press);
    if (mode==2) voxel_tick(&field,held,press);
    sound_tick(gems,stock,vy);
#endif
    steps++;
}

static void render(void)
{
    packet line;
    if (mode==1) race_scene(&canvas,&track,steps);
#ifdef GPU_RALLY
    else if(mode==2)city_scene(&canvas,&field);
#else
    else if (mode==2) voxel_scene(&canvas,&field);
#endif
    else demo(&canvas,steps/3);
    if (upload_count(&canvas)) {
        for (unsigned i=0;i<upload_count(&canvas);i++) {
            texture_packet(&canvas,&line,i);
            if (!reference(&line,screen_pixels[0],tex)) abort();
        }
    }
    for (unsigned y=0;y<HEIGHT;) {
        encode_line(&canvas,&line,y);
        if (!reference(&line,screen_pixels[y],tex) || canvas.skipped) {
            fprintf(stderr,"Bad packet in scene %u at tick %u row %u\n",mode,steps,y);
            exit(1);
        }
#ifdef GPU_RALLY
        if(mode==2){
            uint16_t pair[2*WIDTH];
            memcpy(pair,screen_pixels[y],sizeof screen_pixels[y]);
            city_pair(&canvas,pair,y);
            memcpy(screen_pixels[y],pair,sizeof screen_pixels[y]);
            memcpy(screen_pixels[y+1],pair+WIDTH,sizeof screen_pixels[y+1]);
            y+=2;
            continue;
        }
#endif
        if (canvas.composite) canvas.composite(&canvas,screen_pixels[y],y);
        unsigned n=mode==1?race_rows(density,track.mode,y):1;
        if (n==2) memcpy(screen_pixels[y+1],screen_pixels[y],sizeof screen_pixels[y]);
        y+=n;
    }
    if (canvas.peak>peak) peak=canvas.peak;
    frame_id++;
}

// One shared control sequence for the headless replay and preview demo.
static void pilot(void)
{
    if (mode==1) advance(race_pilot(&track),track.mode==READY?PAUSE:0);
#ifdef GPU_RALLY
    else if(mode==2){city_demo(&field);sound_tick(0,0,0);steps++;}
#else
    else if (mode==2) advance(voxel_pilot(&field),!field.done && steps%72==0?PAUSE:0);
#endif
    else advance(0,0);
}

static bool audible_block(void)
{
    for (unsigned i=0;i<CHUNK;i++) if (block[i]!=128) return true;
    return false;
}

static void check_audio(void)
{
    effects=true;
    reset(1);
    advance(0,0);
    assert(!audible_block());
    advance(0,PAUSE);
    for (int i=0;i<320;i++) pilot();
    assert(audible_block());
    advance(0,PAUSE);
    assert(!audible_block());
    reset(2);
#ifdef GPU_RALLY
    advance(GO,0);
    assert(audible_block());
    advance(0,GUIDE);
    assert(!field.driving && !audible_block());
    advance(STRAFE_L,STRAFE_L);
    assert(field.shots==1 && audible_block());
    for(int i=0;i<8;i++)advance(0,0);
    assert(!audible_block());
#else
    advance(0,DIG);
    assert(audible_block() && field.blocks==1);
    advance(0,PLACE);
    assert(audible_block() && !field.blocks);
    for (int i=0;i<7;i++) advance(0,0);
    assert(!audible_block());
    advance(0,PAUSE);
    assert(audible_block());
    advance(0,RESET_CAR);
    assert(!audible_block());
#endif
    reset(3);
    advance(0,0);
    assert(!audible_block());
    puts("PASS preview audio and silence");
}

static int verify(void)
{
    check_audio();
    race finish[COURSES]={0};
    static secondary ending;
    for (int hz=20;hz<=60;hz+=10) {
        for (unsigned course=0;course<COURSES;course++) {
            reset(1);
            track.course=course;
            while (steps<25000 && track.mode!=FINISHED) {
                unsigned next=(frame_id+1)*100/hz;
                while (steps<next && track.mode!=FINISHED)
                    pilot();
                render();
            }
            if (track.mode!=FINISHED || track.cars[0].checkpoint!=
#ifdef GPU_RALLY
                (course==2?26u:course==1?30u:24u)
#else
                12
#endif
                || track.position!=1) return 1;
            if (engine_underruns() || engine_clips() || !engine_samples()) return 1;
            if (hz==20) finish[course]=track;
            else if (finish[course].elapsed!=track.elapsed || finish[course].record!=track.record ||
                     finish[course].contacts!=track.contacts || finish[course].passes!=track.passes) return 1;
            printf("%s %d Hz, %u frames, %.2f s, %u contacts, peak %u\n",
#ifdef GPU_RALLY
                     course==2?"Frost Valley":course?"Copper Pass":"Pine Ridge",
#else
                     course==2?"Pine Park":course?"Red Mesa":"Night Run",
#endif
                     hz,frame_id,track.elapsed*.01,track.contacts,peak);
        }
        reset(2);
#ifdef GPU_RALLY
        while(steps<800){
            unsigned next=(frame_id+1)*100/hz;
            while(steps<next && steps<800)pilot();
            render();
        }
        if(field.jobs!=1 || !field.cash)return 1;
        if(hz==20)ending=field;
        else if(ending.cash!=field.cash || ending.z!=field.z)return 1;
        printf("Palm Quay %d Hz, %u frames, %d cash, peak %u\n",hz,frame_id,field.cash,peak);
#else
        while (steps<3000 && !field.done) {
            unsigned next=(frame_id+1)*100/hz;
            while (steps<next && !field.done)
                pilot();
            render();
        }
        if (!field.done || field.found!=SHARDS) return 1;
        if (hz==20) ending=field;
        else if (ending.ticks!=field.ticks || ending.x!=field.x || ending.z!=field.z) return 1;
        printf("Island %d Hz, %u frames, %.2f s, peak %u\n",hz,frame_id,field.ticks*.01,peak);
#endif
    }
    reset(3);
    for (steps=0;steps<630;steps+=3) render();
    printf("Cube %u frames, peak %u\n",frame_id,peak);
    return 0;
}

#ifdef _WIN32
static unsigned held,pressed;
static DWORD previous;
static bool automatic;
static ghost_bank session_laps;

static void title(HWND win)
{
    const char *path=density==RACE?"native":density==RACE_192?"4/5 rows":"half rows";
    char text[164];
    snprintf(text,sizeof text,"Arcade  |  1 Ridge Run   2 Palm Quay   3 Cube   P Pilot %s   M Sound %s   F1-F3 %s   Esc Exit",
             automatic?"ON":"OFF",effects?"ON":"OFF",path);
    SetWindowTextA(win,text);
}

static unsigned button(WPARAM key)
{
    switch (key) {
    case VK_UP:return GO;
    case VK_DOWN:return BRAKE;
    case VK_LEFT:return LEFT;
    case VK_RIGHT:return RIGHT;
    case VK_RETURN:case VK_SPACE:return PAUSE;
    case 'R':return RESET_CAR;
    case 'A':return STRAFE_L;
    case 'D':return STRAFE_R;
    case 'Q':return DIG;
    case 'E':return PLACE;
    case 'N':return NEW_ISLAND;
#ifdef GPU_RALLY
    case 'H':return HANDBRAKE;
    case 'C':return CAM;
    case 'V':return NOTES;
#endif
    case 'T':return mode==1?TRIAL:0;
    default:return 0;
    }
}

static LRESULT CALLBACK window(HWND win,UINT msg,WPARAM key,LPARAM flags)
{
    switch (msg) {
    case WM_KEYDOWN:
        if (flags&(1L<<30)) return 0;
#ifdef GPU_RALLY
        if(mode==1 && key>=VK_F4 && key<=VK_F9) {
            static const unsigned anchors[]={0,95,205,272,385,535};
            reset(1);track.kind=2;rally_inspect(&track,anchors[key-VK_F4]);
            automatic=false;return 0;
        }
#endif
        if (key==VK_ESCAPE) {DestroyWindow(win);return 0;}
        if (key=='M') {
            if (effects) close_audio();
            else if (!open_audio()) {
                SetWindowTextA(win,"Arcade  |  Cannot open audio device");
                return 0;
            }
            title(win);
            return 0;
        }
        if (key=='P') {
            automatic=!automatic;
            if (automatic && (track.mode==FINISHED || mode==2)) {
                unsigned course=track.course;
                bool trial=track.trial;
                reset(mode);
                track.trial=trial;
                track.course=course;
            }
            title(win);
            return 0;
        }
        if (mode==1 && key=='E') key=VK_F1+(track.detail+1)%3;
        if (key>=VK_F1 && key<=VK_F3) {
            track.detail=key-VK_F1;
            density=key==VK_F1?RACE:key==VK_F2?RACE_192:RACE_120;
            title(win);
            return 0;
        }
        if (key>='1' && key<='3') {
            held=pressed=0;
            silence();
            reset((unsigned)key-'0');
        }
        if (automatic && button(key)) {
            automatic=false;
            title(win);
        }
        held|=button(key);
        pressed|=button(key);
        return 0;
    case WM_KEYUP:held&=~button(key);return 0;
    case WM_KILLFOCUS:silence();held=pressed=0;return 0;
    case WM_TIMER:{
        DWORD now=GetTickCount();
        if (GetForegroundWindow()!=win) {previous=now;return 0;}
        if (now-previous>120) previous=now-120;
        track.ghosts=&session_laps;
        while (now-previous>=10) {
            if (automatic) pilot();
            else advance(held|pressed,pressed);
            pressed=0;
            if (effects) play_block();
            previous+=10;
        }
        render();
        InvalidateRect(win,NULL,FALSE);
        return 0;
    }
    case WM_PAINT:{
        PAINTSTRUCT paint;
        HDC dc=BeginPaint(win,&paint);
        RECT rect;
        GetClientRect(win,&rect);
        struct { BITMAPINFOHEADER h; DWORD masks[3]; } bmp={
            {sizeof(BITMAPINFOHEADER),320,-240,1,16,BI_BITFIELDS},{0xf800,0x07e0,0x001f}};
        StretchDIBits(dc,0,0,rect.right,rect.bottom,0,0,320,240,screen_pixels,
                      (const BITMAPINFO*)&bmp,DIB_RGB_COLORS,SRCCOPY);
        EndPaint(win,&paint);
        return 0;
    }
    case WM_DESTROY:close_audio();PostQuitMessage(0);return 0;
    default:return DefWindowProcA(win,msg,key,flags);
    }
}
static int play(void)
{
    WNDCLASSA wc={0};
    wc.hInstance=GetModuleHandleA(NULL);
    wc.hCursor=LoadCursor(NULL,IDC_ARROW);
    wc.lpfnWndProc=window;
    wc.lpszClassName="ArcadePreview";
    if (!RegisterClassA(&wc)) return 1;
    RECT rect={0,0,960,720};
    DWORD style=WS_CAPTION|WS_SYSMENU|WS_MINIMIZEBOX;
    AdjustWindowRect(&rect,style,FALSE);
    HWND win=CreateWindowA(wc.lpszClassName,"OpenScope Arcade",
        style,CW_USEDEFAULT,CW_USEDEFAULT,rect.right-rect.left,rect.bottom-rect.top,NULL,NULL,wc.hInstance,NULL);
    if (!win) return 1;
    reset(1);
    track.ghosts=&session_laps;
    render();
    title(win);
    ShowWindow(win,SW_SHOW);
    previous=GetTickCount();
    if (!SetTimer(win,1,16,NULL)) return 1;
    MSG msg;
    while (GetMessage(&msg,NULL,0,0)>0) {
        TranslateMessage(&msg);
        DispatchMessage(&msg);
    }
    return 0;
}
#endif

int main(int argc,char **argv)
{
    if (argc==3 && !strcmp(argv[1],"--verify")) {
        if (!strcmp(argv[2],"120")) density=RACE_120;
        else if (!strcmp(argv[2],"192")) density=RACE_192;
        else return 2;
    }
    if (argc>=2 && argc<=3 && !strcmp(argv[1],"--verify")) return verify();
#ifdef _WIN32
    if (argc==1) return play();
#endif
    fprintf(stderr,"Use --verify for the headless replay\n");
    return 2;
}
