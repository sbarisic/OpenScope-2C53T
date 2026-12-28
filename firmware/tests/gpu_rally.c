// Host-only white-box checks. Compile once with the generated stage table.
#include <assert.h>
#include "../src/gpu/race.c"
static scene world;
static ghost_bank times;
static packet packet_buf;
static unsigned peak,drops,frames;
static void check_display(race *r,unsigned frame)
{
    race before=*r;
    race_scene(&world,r,frame);
    // The FPGA reference stops before paint, wheels, weather and cockpit.
    // Exercise that CPU pass under sanitizers too, including replay close-ups.
    assert(world.composite);
    for(unsigned y=0;y<240;y++) {
        uint16_t line[320]={0};
        encode_line(&world,&packet_buf,y);
        world.composite(&world,line,y);
    }
    if(world.skipped)fprintf(stderr,"drop at %d m view %d course %u, %u skipped\n",(int)r->cars->s,r->camera,r->course,world.skipped);
    assert(!world.skipped && !memcmp(r,&before,sizeof *r));
    if(world.peak>peak)peak=world.peak;
    drops+=world.retries;frames++;
}
static void run(race *r,int hz,int render)
{
    unsigned tick=0,last=0;
    while(r->mode!=FINISHED && tick<25000) {
        unsigned end=(++last*100)/hz;
        while(tick<end && r->mode!=FINISHED) {
            unsigned keys=race_pilot(r);
            race_tick(r,keys,0);tick++;
            for(int j=0;j<4;j++)assert(isfinite(r->car.wheel[j].normal) && r->car.wheel[j].normal>=0);
            assert(isfinite(r->car.u) && fabsf(r->car.rate)<=4 && r->gate<=(unsigned)length(r)/100);
        }
        if(render && last%13==0) {
            r->camera=last%4;
            check_display(r,last);
        }
    }
    printf("stage %u car %u %u ms %u gates %u hits %u landings %.2fm\n",
        r->course,r->model,r->finish_ms,r->gate,r->wall_hits,r->car.landings,r->cars->s);
    assert(r->mode==FINISHED && r->finish_ms && !r->recoveries);
    assert(r->sequence==2 && r->gate==(unsigned)length(r)/100);
    if(render) {
        check_display(r,last);
        race_tick(r,0,128);
        for(int i=0;i<1450;i+=9) {
            r->playhead=i;r->angle=i%2;check_display(r,i);
        }
        race_tick(r,0,PAUSE);assert(!r->replay);
    }
}
static float brake_distance(int c)
{
    race r;race_init(&r);r.model=0;r.course=c;rally_inspect(&r,8);
    r.car.u=18;
    for(int i=0;i<4;i++)r.car.wheel[i].omega=18/garage[0].radius;
    for(int j=0;j<800 && r.car.u>.4f;j++)race_tick(&r,BRAKE,0);
    assert(r.car.gear>0 && r.car.u<=.4f);
    return r.cars->s-8;
}
// Replay recorded button intervals in ticks. At the end of the slide
// the opposite rack input should reverse yaw rate without hitting a tree.
static void handling(FILE *csv)
{
    if(csv)fprintf(csv,"course,tick,buttons,station_m,offset_m,speed_ms,rpm,yaw_rate,rack,throttle,front_slip,rear_slip,front_N,rear_N,front_surface,rear_surface\n");
    for(unsigned c=0;c<2;c++) {
        race r;race_init(&r);r.model=0;r.course=c;rally_inspect(&r,8);
        vehicle_state *v=&r.car;
        v->u=15;
        for(int i=0;i<4;i++)v->wheel[i].omega=15/garage[0].radius;
        float slide=0;
        for(int j=0;j<110;j++){
            unsigned buttons=j<35?RIGHT|GO:j<55?RIGHT|HANDBRAKE:j<94?LEFT:0;
            race_tick(&r,buttons,0);
            if(csv)fprintf(csv,"%u,%d,%u,%.3f,%.3f,%.3f,%.1f,%.4f,%.4f,%.3f,%.3f,%.3f,%.1f,%.1f,%u,%u\n",
                c,j,buttons,r.cars->s,r.cars->x,v->u,v->rpm,v->rate,v->rack,v->gas,
                v->wheel[0].slip,v->wheel[2].slip,v->wheel[0].normal,v->wheel[2].normal,
                v->wheel[0].surface,v->wheel[2].surface);
            if(j==54) {
                slide=fabsf(v->v);
                assert(slide>.3f && v->rate>.3f && v->wheel[2].omega==0);
            }
        }
        assert(v->rate<0 && fabsf(v->v)<.15f && !r.wall_hits && fabsf(r.cars->x)<r.width);
        printf("slide %u lateral speed %.3f to %.3f m/s yaw rate %.3f rad/s\n",c,slide,fabsf(v->v),v->rate);
    }
}
// Exercise the same rack and pedal ramps in each run, with just one
// condition changed. These are behavioural checks, not measured car data.
static void balance(void)
{
    float radius[2];
    for(int c=0;c<2;c++) {
        for(int split=0;split<2;split++) {
            race r;race_init(&r);r.model=0;r.course=c;rally_inspect(&r,8);
            r.car.u=12;
            for(int i=0;i<4;i++)r.car.wheel[i].omega=12/garage[0].radius;
            if(split)r.car.x+=r.width;
            for(int i=0;i<90;i++)race_tick(&r,split?BRAKE:RIGHT,0);
            if(split) {
                assert(r.car.yaw<-.05f && !r.wall_hits);
                printf("course %d split braking yaw %.3f rad\n",c,r.car.yaw);
            } else {
                assert(r.car.rate>.1f);
                radius[c]=r.car.u/r.car.rate;
            }
        }
    }
    printf("instantaneous turn radius after 0.9s gravel %.2f tarmac %.2f m\n",radius[0],radius[1]);
    assert(radius[0]>radius[1]);
    float lateral[2],yaw[2];
    for(int i=0;i<2;i++) {
        race r;race_init(&r);r.model=2;r.tc=0;rally_inspect(&r,8);
        r.car.u=12;
        for(int n=0;n<4;n++)r.car.wheel[n].omega=12/garage[2].radius;
        for(int j=0;j<90;j++) {
            race_tick(&r,RIGHT|((j<35||!i)?GO:0),0);
            if(j==65)lateral[i]=r.car.v;
        }
        yaw[i]=r.car.rate;
    }
    printf("RWD power / lift lateral %.3f / %.3f m/s and yaw rate %.3f / %.3f rad/s\n",
           lateral[0],lateral[1],yaw[0],yaw[1]);
    assert(lateral[0]<lateral[1] && yaw[0]<yaw[1]);
}
static void drift_handling(void)
{
    // At 50 km/h on the gravel straight, give each car the same 380 ms
    // turn, 300 ms countersteer and lift. Separate TC-off from Drift.
    for(int model=0;model<3;model++) {
        race r;race_init(&r);r.model=model;rally_inspect(&r,8);
        race_tick(&r,0,PAUSE);race_tick(&r,0,LEFT);
        assert(r.drift==(model==2));
        race_tick(&r,0,LEFT);
        assert(!r.drift && r.tc);
    }
    for(int mode=0;mode<3;mode++) {
        race r;race_init(&r);rally_inspect(&r,8);
        race_tick(&r,0,PAUSE);
        if(mode)race_tick(&r,0,mode==1?BRAKE:LEFT);
        race_tick(&r,0,PAUSE);
        vehicle_state *v=&r.car;
        v->u=14;
        for(int i=0;i<4;i++)v->wheel[i].omega=v->u/garage[2].radius;
        int peak=0;
        unsigned held=0;
        for(int i=0;i<170;i++){
            unsigned key=(i<38?RIGHT:i<68?LEFT:0)|(i<70?GO:0);
            race_tick(&r,key,0);
            int angle=(int)(fabsf(atan2f(v->v,v->u))*57.29578f+.5f);
            if(angle>peak)peak=angle;
            if(r.slide_ticks>held)held=r.slide_ticks;
            if(i==63)check_display(&r,i);
        }
        printf("handling %d peak %d degrees drift %u ms\n",mode,peak,held*10);
        assert(!r.wall_hits && fabsf(v->v)<.3f && fabsf(v->rate)<.1f);
        if(mode!=2) {assert(!held && peak<6);continue;}
        assert(peak>=9 && held>=25 && !r.slide_ticks);
        race_tick(&r,0,PAUSE);race_tick(&r,0,BRAKE);
        assert(!r.drift && r.tc && !r.slip_degrees);
    }
    // Straight-line wheelspin and collision lockout must not earn a drift.
    race r;race_init(&r);rally_inspect(&r,8);r.drift=true;
    for(int i=0;i<130;i++){race_tick(&r,GO,0);assert(!r.slide_ticks);}
    r.car.u=12;r.car.v=4;r.lock=28;
    race_tick(&r,0,0);assert(!r.slide_ticks);
    recover(&r);
    assert(!r.rear_spin && !r.slip_degrees && r.drift);
}

static void rules(void)
{
    race r;race_init(&r);
    r.kind=PROVING;rally_inspect(&r,95);
    r.cars->s=101;r.cars->x=6;update_clock(&r,99);
    assert(r.missed && !r.gate);
    r.cars->s=201;r.cars->x=0;update_clock(&r,199);
    assert(!r.gate);
    recover(&r);assert(!r.missed && r.penalty==5000 && r.cars->s==0);
    r.cars->s=99;update_clock(&r,101);assert(!r.gate);
    r.cars->s=101;update_clock(&r,99);assert(r.gate==1);
    r.cars->s=99;update_clock(&r,101);assert(r.gate==1);
    rally_inspect(&r,12);r.car.x=5;r.car.v=7;locate(&r);collisions(&r,11.9f);
    assert(r.wall_hits && r.car.damage);
    r.mode=FINISHED;r.kind=CHAMPIONSHIP;r.repairs=2;r.car.damage=91;
    for(int i=0;i<3;i++)race_tick(&r,GO,GO);
    assert(!r.repairs && r.car.damage==11);
    race_tick(&r,0,PAUSE);assert(r.course==1 && r.car.damage==11);
    rally_inspect(&r,15);r.car.y+=2;
    race_tick(&r,GO,0);
    for(int i=0;i<4;i++)assert(!r.car.wheel[i].normal);
    for(int i=0;i<105;i++)race_tick(&r,0,0);
    assert(r.car.landings);
    // Reverse through the start area without snapping back to the tangent.
    race_init(&r);rally_inspect(&r,0);
    for(int i=0;i<30;i++)race_tick(&r,RIGHT|BRAKE,0);
    assert(fabsf(r.car.yaw)<.02f && r.car.rack>.4f);
    r.car.yaw=3.14f;r.camera_yaw=r.car.yaw;r.car.u=4;
    check_display(&r,0);
    for(int i=0;i<20;i++)race_tick(&r,0,0);
    assert(r.car.z<0 && r.car.yaw>2.9f);
}
static unsigned texel(int stage,int page,int x,int y)
{
    return (rally_art[stage][page*256+y*8+x/4]>>(4*(x%4)))&15;
}
static void material_checks(void)
{
    // New props must stay out of both mip rectangles. Check every texel
    // against the full-resolution road packed into page zero.
    for(int stage=0;stage<3;stage++){
        for(int stride=2;stride<=4;stride*=2){
            int count=stride*stride;
            for(int y=0;y<32/stride;y++)for(int x=0;x<32/stride;x++){
                int sum=0;
                for(int j=0;j<stride;j++)for(int i=0;i<stride;i++)
                    sum+=texel(stage,0,x*stride+i,y*stride+j);
                unsigned average=(sum+count/2)/count;
                assert(texel(stage,1,x+(stride==4?16:0),y)==average);
            }
        }
        for(int y=8;y<16;y++)for(int x=16;x<24;x++)assert(texel(stage,1,x,y));
        for(int y=24;y<32;y++)for(int x=0;x<8;x++)
            assert(texel(stage,1,x,y)==texel(stage,1,15-x,y));
    }
}
static void clipping_checks(void)
{
    uint16_t rgb[320],atlas[TEX_WORDS]={0};
    // One vertex below the LCD. Test both the viewport and physical edge.
    for(int bottom=213;bottom<=240;bottom+=27) {
        scene_begin(&world,0);viewport(&world,0,24,320,bottom);
        triangle(&world,(screen){80,180,50},(screen){240,180,50},
                 (screen){160,270,50},WHITE,0);
        encode_line(&world,&packet_buf,bottom-1);
        assert(reference(&packet_buf,rgb,atlas) && rgb[160]==WHITE && !rgb[0]);
        if(bottom<240){
            encode_line(&world,&packet_buf,bottom);
            assert(reference(&packet_buf,rgb,atlas) && !rgb[160]);
        }
    }
    // A bridge rail crosses the eye plane. Keep its visible end in either
    // direction, without drawing a post at the intersection.
    road.x=2.35f;road.y=.68f;road.z=road.sn=0;road.cs=1;
    road.horizon=103;road.lens=174;
    patch a={.z=-1},b={.z=3};
    for(int reverse=0;reverse<2;reverse++){
        scene_begin(&world,0);viewport(&world,0,24,320,213);
        bank_faces(&world,reverse?b:a,reverse?a:b,576,1,0);
        encode_line(&world,&packet_buf,212);
        assert(!world.skipped && reference(&packet_buf,rgb,atlas) && rgb[270]);
    }
    // At fixed centreline positions the road should reach the bottom of
    // the bumper view. Stay clear of the end of the generated road.
    race r;race_init(&r);
    for(int c=0;c<3;c++){
        r.course=c;
        for(int d=0;d<length(&r)-8;d+=2){
            rally_inspect(&r,d);r.camera=2;
            race_scene(&world,&r,0);
            strip edge=road.line[212][0];
            assert(edge.z && edge.l<=160 && edge.h>160);
        }
    }
}
static void hud_checks(void)
{
    assert(label_width("11:11.111",2)==label_width("88:88.888",2));
    assert(label_width("--:--.---",2)==label_width("00:00.000",2));
    assert(label_width("FROST VALLEY",3)<=195);
    assert(label_width("LEFT DRIFT",2)<=108);
    assert(label_width("RIGHT RACK   TRIG QUIT",2)<=304);
    for(int size=1;size<=7;size++) {
        if(size>3 && size!=7)continue;
        int height=size==1?6:size*5;
        unsigned edges=0;
        for(int y=-1;y<=height;y++){
            uint16_t p[320]={0};
            label(p,0,y,size,"123",WHITE);
            for(unsigned x=0;x<320;x++){
                if(y<0 || y>=height || x>=15u*size)assert(!p[x]);
                if(p[x] && p[x]!=WHITE)edges++;
            }
            label(p,-3,y,size,"123",WHITE);
            label(p,319,y,size,"123",WHITE);
        }
        assert(edges>0);
    }
}
int main(int argc,char **argv)
{
    setbuf(stdout,NULL);
    FILE *csv=argc>1?fopen(argv[1],"w"):NULL;
    if(argc>1)assert(csv);
    handling(csv);if(csv)fclose(csv);
    rules();balance();drift_handling();hud_checks();material_checks();clipping_checks();
    race r;race_init(&r);
    assert(r.model==2 && garage[r.model].split==0);
    for(unsigned angle=0;angle<=180;angle++) {
        r.showcase=angle;
        check_display(&r,angle);
        assert(hero.count>125 && hero.count<224);
        if(angle>=18 && angle<=24) {
            // Both bumper corners are visible across the side-on transition.
            int front=0,tail=0;
            for(int j=0;j<hero.count;j++) {
                front+=hero.panels[j].tex==10;
                tail+=hero.panels[j].tex==11;
            }
            assert(front>=8 && tail>=8);
        }
    }
    // The side and rear skins must meet in red at the wrap. Verify both
    // corners of the rear map, and that the side lens tapers before the arch.
    for(int y=12;y<=15;y++) {
        unsigned red=coach[2][128*y];
        assert((red&0xf800)>=0xa000 && (red&0x07e0)<0x0440);
        assert(red==coach[2][128*y+127]);
        unsigned tip=coach[0][128*(y-3)];
        assert((tip&0xf800)>=0xa000 && (tip&0x07e0)<0x0440);
        assert((coach[0][128*(y-3)+9]&0x07e0)>=0x0440);
    }
    for(int angle=40;angle<=90;angle+=50) {
        r.showcase=angle;
        race_scene(&world,&r,0);
        unsigned changed=0;
        for(int y=44;y<203;y++) {
            uint16_t off[320]={0},on[320]={0};
            road.brake=0;hero_row(off,y);
            road.brake=1;hero_row(on,y);
            for(unsigned x=0;x<320;x++)
                if(on[x]!=off[x] && (off[x]&0xf800)>=0xa000)changed++;
        }
        assert(changed>12);
    }
    race_tick(&r,0,PAUSE);race_tick(&r,GO,GO);
    assert(r.penalty==3000);
    rally_inspect(&r,45);
    for(int j=0;j<100;j++)race_tick(&r,BRAKE,0);
    assert(r.car.gear<0 && r.car.u<0 && r.cars->s<45);
    race_tick(&r,0,RESET_CAR);assert(r.penalty==5000);
    race_tick(&r,0,PAUSE);float x=r.car.x;
    unsigned t=r.elapsed;
    for(int j=0;j<100;j++)race_tick(&r,GO,0);
    assert(r.mode==PAUSED && r.elapsed==t && r.car.x==x);
    race_tick(&r,0,CAM);race_tick(&r,0,PAUSE);
    race_tick(&r,0,256);assert(r.car.gear==2);
    r.manual=0;
    rally_inspect(&r,45);r.car.x+=r.width;
    race_tick(&r,0,0);assert(r.car.wheel[0].surface!=r.car.wheel[1].surface);
    rally_inspect(&r,45);
    for(int j=0;j<170;j++)race_tick(&r,GO,0);
    for(int j=0;j<18;j++)race_tick(&r,HANDBRAKE|LEFT,0);
    assert(r.car.wheel[2].omega==0 && r.car.rate<0);
    float gravel=brake_distance(0),tar=brake_distance(1),snow=brake_distance(2);
    printf("braking 18m/s gravel %.2f tarmac %.2f snow %.2f\n",gravel,tar,snow);
    assert(tar<gravel && gravel<snow);
    for(int model=0;model<3;model++){
        race_init(&r);r.ghosts=&times;r.model=model;
        race_tick(&r,0,TRIAL);race_tick(&r,0,PAUSE);
        unsigned sum=0;
        for(int c=0;c<3;c++){
            run(&r,30,1);
            sum+=r.finish_ms;
            assert(r.event_ms==sum && r.course==(unsigned)c && r.record==r.finish_ms);
            if(!model) {
                unsigned rates[]={20,45,60};
                for(int j=0;j<3;j++){
                    race a;race_init(&a);a.model=0;a.course=c;
                    race_tick(&a,0,PAUSE);run(&a,rates[j],0);
                    assert(a.finish_ms==r.finish_ms && a.gate==r.gate);
                }
            }
            race_tick(&r,0,PAUSE);
        }
        assert(r.mode==READY);
    }
    printf("PASS %u scenes peak %u retries %u\n",frames,peak,drops);
}
