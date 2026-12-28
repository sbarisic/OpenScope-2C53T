// Cockpit and weather are composited on the expanded LCD row. Never
// allocate a frame-sized alpha buffer or read the panel during scanout.
static void cockpit(const race *r,uint16_t *p,int y)
{
    if(r->course==1 && y<158){
        int w=153-y;
        int x=133+w*road.blade/100;
        fill(p,x-1,x+2,0x1062);
        fill(p,x+91,x+93,0x1062);
    }
    int t=140-y;
    if(t>0){
        int pillar=t*3/5-12;
        fill(p,0,pillar,0x10a4);fill(p,pillar,pillar+5,0x31a7);
        fill(p,320-pillar,320,0x10a4);fill(p,315-pillar,320-pillar,0x31a7);
    }
    if(y<34)fill(p,0,320,0x1082);
    if(y>137) {
        int pad=195/(y-137);
        fill(p,pad,320-pad,road.sedan?0x1b35:0x50c5);
    }
    if(y<149)return;
    fill(p,0,320,y==149?0x630e:y<154?0x2946:0x10a3);
    int h=y-194;
    if(h>=-28 && h<=28){
        int dx=sqrtf(784-h*h);
        for(int i=106;i<=176;i+=70){
            fill(p,i-dx,i+dx+1,0x8430);fill(p,i-dx+2,i+dx-1,0x0842);
        }
        // Calibrated 0..8200 rpm swing with an orange redline.
        static const int8_t ticks[][2]={{-18,15},{-23,5},{-23,-6},{-18,-16},
            {-10,-21},{0,-23},{10,-21},{18,-16},{23,-6},{23,5},{18,15}};
        for(int i=0;i<11;i++)if(abs(h-ticks[i][1])<=1)
            fill(p,105+ticks[i][0],108+ticks[i][0],i>=9?0xf961:0xfed4);
        for(int i=0;i<=19;i++)if(h==road.rev_y*i/19)
            fill(p,105+road.rev_x*i/19,108+road.rev_x*i/19,0xfa82);
        if(abs(h)<3)fill(p,103,109,0xdedb);
        label(p,162,y-201,1,"KM/H",SOFT);
        label(p,162,y-189,2,road.speed,WHITE);
        char gear[]={r->car.gear<0?'R':(char)('0'+r->car.gear),0};
        label(p,136,y-189,2,gear,AMBER);
    }
    if(y>169 && y<194) {
        fill(p,240,311,0x0801);
        for(int i=0;i<4;i++)if((y-170)%6<2)fill(p,245,306,0x526a);
    }
    label(p,247,y-201,1,types[r->model],SOFT);
    int k=224-y;
    if(k<=69){
        int w=sqrtf(69*69-k*k);
        int inner=k>59?0:(int)sqrtf(59*59-k*k);
        for(int sign=-1;sign<=1;sign+=2){
            int x=141+sign*inner,outer=141+sign*w;
            fill(p,sign<0?outer:x,sign<0?x:outer,0x2925);
            fill(p,outer-1,outer+1,0x4a29);
        }
        if(abs(k-road.steer_y)<7)fill(p,138+road.steer_x,144+road.steer_x,AMBER);
        if(road.steer_y && k<=17) {
            int x=141+road.steer_x*k/road.steer_y;
            if(abs(x-141)<w) fill(p,x-5,x+6,0x2125);
        }
    }
}

static void weather(const race *r,uint16_t *p,int y)
{
    if(!r->quality)return;
    int tick=r->elapsed, c=r->course;
    // The integer hash ties particles to simulation time, independent of FPS.
    if(c && (c==2 || road.view==3 || (r->cars->s>960 && r->cars->s<1420))) {
        unsigned n=(unsigned)(y-24+384-(tick*(c==2?1:3))%192)%192;
        if(n%3==0 || c==1){
            int x=(n*(n+197)/3+tick/4+(c==1?y/4:0))%319;
            if(c==1)x=((n/6)*137+y/4)%319;
            if(road.view!=3 || (y<138 && y>34 && abs(x-160)<95+y/3)) {
                p[x]=car_mix(WHITE,p[x],c==2?23:9);
                if(c==2)p[x+1]=car_mix(WHITE,p[x+1],12);
            }
        }
        if(c==1 && road.view==3 && y>45 && y<122 && y%9==2) {
            int x=(y*43+tick/120*53)%235+44;
            if(x<133+road.blade*(153-y)/100){
                p[x]=car_mix(WHITE,p[x],18);p[x+1]=car_mix(0,p[x+1],11);
            }
        }
    }
    if(road.view || r->replay || r->cars->v<5)return;
    int dy=y-hero.ground;
    if(dy< -27 || dy>26)return;
    if(r->flare && dy>=10 && dy<=14){
        for(int i=-1;i<=1;i+=2){
            int x=hero.center+i*21;
            fill(p,x-4,x+4,0xfa02);fill(p,x-2,x+2,0xff51);
        }
    }
    if(c==1 && !r->skid && !r->braking)return;
    unsigned stain=c?0xdedf:r->car.wheel[2].surface==MUD?0x61e5:0xe532;
    for(int i=0;i<18;i++) {
        int age=(tick*2+i*13)%44;
        int x=hero.center+(i%2?1:-1)*(29+age)+i%7;
        int d=abs(dy-14+age*3/4-i%9),radius=age/4+2;
        if(d>radius)continue;
        int w=radius-d/2;
        for(int j=x-w;j<x+w;j++) if((unsigned)j<320)
            p[j]=car_mix(stain,p[j],(46-age)/4);
        if(!d && age<24)fill(p,x,x+2,c?WHITE:0x6286);
    }
}
