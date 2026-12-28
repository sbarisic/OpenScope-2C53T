// The central road remains uncovered. All instrumentation lives in the
// native rows even when the scenery is sampled at half height.
static void instruments(scene *s,packet *p,int y)
{
    const race *r=s->user;
    unsigned accent=r->course?0xff06:0x47ff;
    if (y<24) {
        if (y==22) bar(s,p,0,320,65535,0x2930);
        if (y==23) {
            bar(s,p,0,320,65535,0x1848);
            bar(s,p,0,(int)(loop(r->cars[0].s)*(320.f/TRACK)),65535,accent);
        }
        if (y>2 && y<20) {
            bar(s,p,94-y/3,96-y/3,65535,0x5af1);
            bar(s,p,218-y/3,220-y/3,65535,0x5af1);
        }
        return;
    }
    if (y<213) return;
    if (y==213) bar(s,p,0,320,65535,accent);
    int h=y-214;
    bar(s,p,0,63-h/2,65535,0x194c);
    caption(s,p,6,219,3,y,road.speed,0xffff);
    caption(s,p,64,222,2,y,"KM/H",accent);
    if (r->guide) {navigator(s,p,y);return;}
    unsigned v=(unsigned)(10*r->cars[0].v);
    char gear[2]={(char)('1'+v/144),0};
    bar(s,p,116-h/3,143-h/3,65535,r->braking?0xf9a8:accent);
    caption(s,p,119,219,3,y,gear,0x0845);
    // Segments track the engine oscillator's speed and gear change.
    unsigned rev=v?4+((v%144)*11)/144:0;
    for (unsigned i=0;i<15;i++) {
        int start=150+i*8-h/3;
        if (y>=225-(int)i/3 && y<234)
            bar(s,p,start,start+6,65535,i<rev?(i>=12?0xfb25:i>=9?0xff66:accent):0x29af);
    }
    if (y>=216 && y<=237) {
        int path=road.route[237-y];
        bar(s,p,path-3,path+4,65535,0x4ab0);
        bar(s,p,path-1,path+2,65535,0xffff);
        if (y>=233) bar(s,p,292,299,65535,0xf945);
    }
}

static void selector(scene *s,packet *p,int y)
{
    const race *r=s->user;
    static const char *names[]={"FALCON GT","VECTOR RS","APEX V8"};
    unsigned accent=r->course?0xff46:0x4fff;
    if (y<24 || y>=204) bar(s,p,0,320,65535,0x0845);
    if (y==24 || y==203) bar(s,p,0,320,65535,accent);
    caption(s,p,12,7,2,y,r->course==2?"PINE PARK":r->course?"RED MESA":"NIGHT RUN",accent);
    caption(s,p,184,7,2,y,r->trial?"TIME TRIAL":"ARCADE RACE",0xfffa);
    if (y>=26 && y<43) bar(s,p,0,320,65535,0x10a8);
    caption(s,p,12,30,2,y,"SELECT",0x96b9);
    caption(s,p,86,30,2,y,r->detail==2?"1/2":r->detail?"4/5":"NATIVE",0xffff);
    caption(s,p,184,30,2,y,"TRIGGER  MODE",0x96b9);
    caption(s,p,11,209,2,y,"UP/DOWN",0x96b9);
    caption(s,p,105,209,2,y,names[r->model],accent);
    caption(s,p,11,224,2,y,"L/R",0x96b9);
    caption(s,p,105,224,2,y,"COURSE",0xfffc);
    if (y>=208 && y<237) bar(s,p,228-(y-208)/3,313-(y-208)/3,65535,accent);
    caption(s,p,237,217,2,y,"OK GO",0x0845);
    if (r->battery_warning) show_low_battery(s,p,y);
}
