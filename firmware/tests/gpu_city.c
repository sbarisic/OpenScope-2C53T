// Host-only simulation, compositor and packet regression tests for Palm Quay.
#include "city.h"
#include "index_wire.h"
#include <assert.h>
#include <stdio.h>
#include <string.h>

static city v;
static scene s;
static packet packet_row;
static uint16_t rgb[WIDTH],atlas[TEX_WORDS];
static unsigned frames,short_rows,peak,retries;

static void draw(void)
{
    city_scene(&s,&v);
    assert(s.composite && v.count<=CITY_PROPS);
    for(unsigned y=0;y<HEIGHT;y++){
        index_palette colors;
        encode_line(&s,&packet_row,y);
        assert(!s.skipped && reference(&packet_row,rgb,atlas));
        assert(index_build(&packet_row,&colors));
        short_rows+=index_fits(&packet_row);
        s.composite(&s,rgb,y);
    }
    if(s.peak>peak)peak=s.peak;
    retries+=s.retries;
    frames++;
}

int main(void)
{
    city_begin(&v);
    for(int i=0;i<800;i++)city_demo(&v);
    assert(v.jobs==1 && v.task==1 && v.cash==263 && !v.clock);
    draw();
    city_begin(&v);
    city_tick(&v,0,GUIDE);
    assert(!v.driving);
    city_tick(&v,0,GUIDE);
    assert(v.driving==1);
    city_tick(&v,0,GUIDE);
    for(int i=0;i<180;i++)city_tick(&v,GO|256,0);
    city_tick(&v,0,GUIDE);
    assert(v.driving==2);
    city_tick(&v,0,1024);
    int deadline=v.clock;
    assert(deadline>4000);
    city_tick(&v,0,TRIAL);
    for(int i=0;i<200;i++)city_tick(&v,GO,0);
    assert(v.map && v.clock==deadline);
    city_tick(&v,0,TRIAL);
    city_tick(&v,0,PAUSE);
    city_tick(&v,GO,0);
    assert(v.paused && v.clock==deadline-1);
    city_tick(&v,0,PAUSE);
    while(v.clock)city_tick(&v,0,0);
    assert(!v.cash && !v.jobs);
    for(int i=0;i<45;i++)city_tick(&v,GO,0);
    city_tick(&v,0,GUIDE);
    assert(v.driving==2);
    city_tick(&v,0,RESET_CAR);
    assert(!v.speed && !v.yaw);

    city_begin(&v);
    v.x=102.79f;v.speed=18;v.yaw=1.5708f;
    city_tick(&v,GO,0);
    assert(v.heat && v.x<102.81f && v.speed<0);
    v.cash=250;v.speed=0;v.police=(cab){v.x,v.z,0};
    for(int i=0;i<151;i++)city_tick(&v,0,0);
    assert(!v.heat && v.cash==150);
    v.heat=1200;v.police=(cab){0,192,0};
    for(int i=0;i<352;i++)city_tick(&v,0,0);
    assert(!v.heat && v.cash==150);

    // Shoot from the pavement. An adjacent bystander flees, the target
    // falls and a responding officer can fire back.
    city_begin(&v);
    city_tick(&v,0,GUIDE);
    v.people[0]=(pedestrian){v.x,v.z+6,0,0,1};
    v.people[1]=(pedestrian){v.x-1,v.z+9,0,0,1};
    city_tick(&v,128,0);
    assert(v.shots==1 && v.rounds[0]==9 && v.people[0].down);
    assert(v.stars==2 && v.people[1].panic && v.hitmark);
    draw();
    v.police=(cab){v.x,v.z+5,0};
    v.retaliate=1;v.deployed=true;
    city_tick(&v,0,0);
    assert(v.health==80 && v.injury && v.return_fire);
    city_tick(&v,0,1024);
    assert(v.weapon==1);
    for(int i=0;i<275;i++){
        city_tick(&v,128,0);
        if(i%5==0)draw();
    }
    assert(v.backup && v.stars==3 && v.reload && v.rounds[1]==0);
    while(v.reload)city_tick(&v,0,0);
    assert(v.rounds[1]==24);
    city_tick(&v,0,GUIDE);
    unsigned shots=v.shots;
    city_tick(&v,128,0);
    assert(v.driving && v.shots==shots);
    // A solid building between two streets must block targeting.
    city_begin(&v);city_tick(&v,0,GUIDE);
    v.x=16;v.z=5;v.people[0]=(pedestrian){16,27,0,0,-1};
    city_tick(&v,128,0);
    assert(!v.people[0].down && v.stars==1);

    for(int i=0;i<8;i++){
        city_begin(&v);city_preset(&v,i);draw();
    }
    for(int i=0;i<360;i++){
        city_begin(&v);
        v.x=i%2?96:0;v.z=32+(i*11)%160;
        v.look=v.yaw=(i-180)*.017453293f;
        v.ticks=i*137;v.quality=i%3;
        v.rate=310;v.battery_warning=i%4==0;
        v.cash=99999;v.speed=29;v.clock=3000;
        if(i%5==0)v.driving=0;
        draw();
    }
    printf("Palm Quay: %u frames, %u/%u short rows, peak %u, %u retries\n",
           frames,short_rows,frames*HEIGHT,peak,retries);
    return 0;
}
