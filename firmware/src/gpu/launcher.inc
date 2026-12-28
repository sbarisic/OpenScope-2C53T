static void artwork(unsigned which,int y,uint16_t *line)
{
    for (int x=0;x<144;x++) {
        int dy=y-31,dx=x-99;
        uint16_t c=tint(which?0xff94:0xf9d1,which?0x32df:0x1009,y*32/84);
        if (dx*dx+dy*dy<290 && (which || y<33 || y%5<3)) c=which?0xfffe:0xfe69;
        if (!which) {
            unsigned seed=(unsigned)(x/11)*17719;
            int roof=26+(seed%18);
            if (y>roof && x%11<10) {
                c=0x184d;
                if (y%6==0 && x%11<4) c=0x05bf;
            }
            if (y>45) {
                int w=(y-44)*2,d=abs(x-72);
                c=d<w?0x210b:0x0948;
                if (abs(d-w)<=2) c=y%10<6?0xffdb:0xfa0e;
                if (d==w/3 && y%9<5) c=0x9dfa;
            }
            if (y>=55 && y<63 && abs(x-71)<11+(y-55)) c=0x1b35;
            if (y>=61 && y<74 && abs(x-71)<22) c=0xfaa3;
            if (y>=67 && y<71 && abs(x-71)<20) c=abs(x-71)>8?0xff14:0x5906;
            if (y>=74 && y<77 && abs(x-71)>11 && abs(x-71)<21) c=0;
        } else {
#ifdef GPU_RALLY
            // Shaded hotel fronts, sea wall and a palm over the boulevard.
            c=tint(0xff7a,0x453c,y*32/50>32?32:y*32/50);
            if(dx*dx+dy*dy<145)c=0xfffd;
            if(y>=44)c=y>56?0xeed6:0x3577;
            int edge=abs(x-66),depth=y-46;
            if(depth>0 && edge<depth*2)c=abs(edge-depth)<2?0xf6c9:0x632c;
            if(x<65 && y>8+x/2 && y<70-x/3) {
                c=x<33?0xf5b2:0xb6b6;
                if((y+x/6)%8<4 && x%9>2)c=0x33b0;
                if((y+x/6)%8==4)c=0xff9a;
            }
            int u=x-119,t=abs(u);
            if(y>21 && y<68 && abs(u-(y-22)/9)<2)c=0x49a5;
            if(t<23 && (abs(y-17-t*t/35)<4 || abs(y-25+t/3-t*t/31)<3))c=0x2307;
            if(t<10 && abs(y-15+t/2)<4)c=0x4467;
#else
            if (y>41) c=0x259c;
            for (int i=0;i<4;i++) {
                int u=x-(i==0?105:i==1?25:i==2?68:127);
                int t=y-(i==0?46:i==1?54:i==2?63:74);
                int w=28-abs(u);
                if (w>0 && t>=-w/2)
                    c=t<w/2?0xa786:t<w/2+5?(u<0?0x3cc7:0x2be7):(u<0?0x824e:0x59d0);
            }
            if (x>=61 && x<75 && y>=23 && y<59) c=x<67?0xff8a:0xfd63;
            if (x>=61 && x<75 && y>=22 && y<26) c=0xffff;
            if (x>14 && x<23 && y>=26 && y<51) c=0x884a;
            if (x>7 && x<30 && y>=16 && y<38) c=x<18?0x46ed:0x14e9;
#endif
        }
        line[x]=c;
    }
}

// No full-screen buffer. The illustrations are immutable and can stay
// in display RAM when moving focus, changing SPI rate or sampling power.
static void launcher(void)
{
    static unsigned old_focus,old_rate,old_battery,old_message;
    uint16_t line[144];
    unsigned bg=0x0845,white=0xffff,dim=0x9516,accent=focus?0x66fc:0xfe06;
    bool fresh=!launcher_visible;
    if (fresh) {
        lcd_clear(bg);
        lcd_draw_string(10,9,"OPENSCOPE",white,bg);
        lcd_draw_string(90,9,"ARCADE",0x66fc,bg);
        lcd_fill_rect(10,206,300,1,0x21cd);
        for (unsigned i=0;i<2;i++) {
            lcd_set_window(12+i*154,37,144,84);
            for (int y=0;y<84;y++) {
                artwork(i,y,line);
                lcd_write_pixels(line,144);
            }
        }
    }
    if (fresh || old_rate!=game_rate) {
        old_rate=game_rate;
        lcd_draw_string(159,9,game_rate==48?" 48 MHz ":game_rate==30?" 30 MHz ":"60 MHz *",
                        game_rate==60?0xfe06:dim,bg);
    }
    battery_info_t b=battery_info();
    bool low=battery_is_critical();
    unsigned power=(b.mv?256u+b.pct:0u)|(low?512:0)|(b.state==BAT_CHARGING?1024:0);
    if (fresh || power!=old_battery) {
        old_battery=power;
        unsigned tint=low?0xfb07:b.state==BAT_CHARGING?0x67ed:white;
        if (b.mv) snprintf(reply,sizeof reply,"%3u%%",b.pct);
        else strcpy(reply," --%");
        lcd_draw_string(244,9,reply,tint,bg);
        lcd_fill_rect(283,11,24,12,tint);
        lcd_fill_rect(307,14,2,6,tint);
        lcd_fill_rect(285,13,20,8,bg);
        unsigned w=b.mv?(battery_fill(b.pct)+2)/5:0;
        if (w) lcd_fill_rect(285,13,w,8,tint);
    }
    if (fresh || focus!=old_focus) {
        for (unsigned i=0;i<2;i++) {
            unsigned x=10+i*154;
            unsigned fill=i==focus?accent:0x190b;
            lcd_fill_rect(x,35,148,2,fill);
            lcd_fill_rect(x,37,2,84,fill);
            lcd_fill_rect(x+146,37,2,84,fill);
            lcd_fill_rect(x,121,148,30,fill);
#ifdef GPU_RALLY
            lcd_draw_string(x+38,128,i?"PALM QUAY":"RIDGE RUN"
#else
            lcd_draw_string(x+(i?30:38),128,i?"BEACON ISLE":"NIGHT RUN"
#endif
                ,i==focus?bg:white,fill);
        }
        // Fixed-width labels overwrite the old instructions directly.
#ifdef GPU_RALLY
        lcd_draw_string(12,162,focus?"Arrows drive/walk  MOVE enter/exit":"Up throttle  Down brake  L/R steer",white,bg);
        lcd_draw_string(12,181,focus?"SELECT job  TRIGGER map  OK pause     ":
            "OK start/pause  AUTO reset  PRM slide "
#else
        lcd_draw_string(12,162,focus?"Arrows move  OK jump  CH1/2 strafe":"Up throttle  Down brake  L/R steer",white,bg);
        lcd_draw_string(12,181,focus?"MOVE dig  SELECT build  AUTO pause    ":
            "OK start/pause  AUTO recover  PRM mute"
#endif
            ,dim,bg);
    }
    unsigned message=low?1:((fault<<8)|run.error)<<1;
    if (fresh || old_message!=message || focus!=old_focus) {
        old_message=message;
        if (low) strcpy(reply,"Low battery   Connect USB");
        else if (fault || run.error)
            snprintf(reply,sizeof reply,"GPU error %u / %u   SELECT details",fault,run.error);
        else strcpy(reply,"OK Play    SELECT Tests    PRM Speed");
        unsigned n=strlen(reply);
        while (n<37) reply[n++]=' ';
        reply[n]=0;
        lcd_draw_string(12,215,reply,message?0xfb07:accent,bg);
    }
    old_focus=focus;
    launcher_visible=true;
    show=false;
}
