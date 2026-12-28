// Coordinates are in 4 cm steps, relative to the back of the car.
// The same camera and mesh serve the four drivers. Paint, heading,
// camera distance and suspension are independent for each car.
typedef struct {
    float x,y,z,sn,co,roll,pitch;
    unsigned depth;
} chassis;

static screen project_car(const chassis *c,int x,int y,int z,unsigned layer)
{
    float k=road.lens/(c->z+z*c->co-x*c->sn);
    return (screen){160+k*(c->x+x*c->co+z*c->sn),
                    road.horizon+k*(c->y-.04f*y+x*c->roll+z*c->pitch),c->depth+layer};
}

// Only drop decorative facets when the command queue is full. The
// underlying opaque body and wheels remain valid without their trim.
static void finish_panel(scene *s,screen a,screen b,screen c,screen d,unsigned color)
{
    triangle(s,a,b,c,color,GPU_DECAL);
    triangle(s,a,c,d,color,GPU_DECAL);
}

static void strip(scene *s,const chassis *c,int l,int r,int y,int z,
                  int top,int back,unsigned h,unsigned rgb)
{
    finish_panel(s,project_car(c,l,y,z,h),project_car(c,r,y,z,h),
                 project_car(c,r,top,back,h),project_car(c,l,top,back,h),rgb);
}

// Mirror the two halves of the fascia, lights, wing and wheels. The
// painted strips are coplanar decals. Depth bias separates their layers.
static void vehicle(scene *s,float x,float y,float z,float yaw,int id)
{
    const race *r=s->user;
    if (z>68 || fabsf(x)>z+3) return;
    float sn=gpu_sin(yaw),co=gpu_cos(yaw);
    unsigned model=id?(unsigned)(id+1)%3:r->model;
    unsigned lod=id?r->lod[id]:0;
    if (z>53) lod=3;
    else if (z>34 && lod<2) lod=2;
    else if (z>18 && lod<1) lod=1;
    float dist=loop(r->cars[id].s);
    float bank=curvature(r,dist)*.22f;
    chassis c={x,y,z,sn*.04f,co*.04f,bank+(id?0:.0016f*r->steer),
               id?0:.0009f*r->load,(unsigned)fminf(65000,260000/z)};
    static const uint16_t paint[]={0xfd43,0x1efc,0xfe44,0xb23f};
    static const uint16_t livery[]={0xfd43,0x5ff6,0xf9cd};
    unsigned base=id?paint[id]:livery[model];
    float darkness=r->course?0:clamp(fminf(dist-555,825-dist)/25,0,1);
    unsigned ambient=(unsigned)(31-darkness*(9+4*gpu_sin(dist*.39269908f)));
    unsigned fog=r->course?0xfdb2:0x624f;
    unsigned body=illuminate(base,ambient,fog,(unsigned)clamp((z-10)*.32f,0,20));
    unsigned ink=tint(body,0x0804,16);
    if (lod==3) {
        strip(s,&c,-22,22,2,0,15,0,20,body);
        strip(s,&c,-15,15,15,0,25,36,19,ink);
        for (int k=-1;k<=1;k+=2)
            strip(s,&c,k*10,k*23,8,0,15,0,25,0xf944);
        return;
    }
    unsigned colors[]={0x0804,ink,body,tint(body,0xffff,22),0x2112,0x455b,
        0x0846,0xffff,!id && r->braking?0xffce:0xf903,0xffd0,0x9494,0x2129};
    // Cross sections follow the diffuser, boot, glass, roof and bonnet.
    // Back-facing sides are discarded according to the actual viewpoint.
    static const int8_t profile[][4]={
        {21,3,0,0},{25,7,0,1},{25,15,0,2},{23,17,6,3},
        {22,17,17,2},{16,27,40,4},{16,28,45,5},
        {16,28,63,2},{22,16,79,4},{21,13,98,2}
    };
    static const int8_t hatch[][4]={
        {20,3,0,0},{23,7,0,1},{23,15,0,2},{22,18,3,3},
        {21,19,6,2},{18,32,14,4},{18,33,19,5},
        {18,33,51,2},{20,16,70,4},{20,12,84,2}
    };
    static const int8_t wedge[][4]={
        {22,3,0,0},{26,6,0,1},{26,14,0,2},{25,16,5,3},
        {23,16,24,2},{15,23,49,4},{15,24,55,5},
        {14,24,65,2},{21,13,87,4},{21,9,104,2}
    };
    const int8_t (*shape)[4]=model==1?hatch:model==2?wedge:profile;
    colors[4]=r->course?0x32d4:0x20ce;
    colors[5]=tint(colors[4],r->course?0xdfff:0x55ff,12);
    // Camera-to-car vector in the car's local frame. Only the side
    // facing the camera may show wheels, even when the car is off-centre.
    float view=x*co-z*sn;
    int side=view<0?1:-1;
    screen l={0},b={0},bottom={0};
    for (unsigned j=0;j<sizeof profile/sizeof *profile;j++) {
        const int8_t *v=shape[j];
        unsigned layer=26-2*j;
        screen a=project_car(&c,-v[0],v[1],v[2],layer);
        screen d=project_car(&c,v[0],v[1],v[2],layer);
        screen low=project_car(&c,side*24,4,v[2],layer-1);
        if (j) {
            l.iz=b.iz=c.depth+layer;
            unsigned color=colors[v[3]];
            if (!id && r->quality && (j==5 || j==7)) {
                // Reflected strip of sky slides across the glass with yaw.
                unsigned glint=(unsigned)clamp(16+20*sn,4,28);
                unsigned shine=j==5?(r->course?0xb7bf:0x66bf):0xfffc;
                lit_point left={l,tint(color,shine,glint)},right={b,color};
                lit_point top={d,tint(color,shine,32-glint)},corner={a,color};
                lit_triangle(s,left,right,top,0);
                lit_triangle(s,left,top,corner,0);
            } else panel(s,l,b,d,a,color);
            if (j>=4 && fabsf(view)>1) {
                screen u=side<0?l:b,w=side<0?a:d;
                u.iz=w.iz=bottom.iz=c.depth+layer-1;
                panel(s,u,w,low,bottom,j==6 || j==7?0x1932:tint(body,0x2111,21));
            }
        }
        l=a;b=d;bottom=low;
    }
    // Each strip has two horizontal edges. Near cars also have tyres,
    // a split brake bar, exhausts, racing stripes and a supported wing.
    static const int8_t trim[][9]={
        // left, right, y, z at each edge, then palette index
        {0,27,0,-2, 0,26,0,94,0},
        {16,24,0,4, 16,24,7,4,0},
        {0,23,8,0, 0,23,14,0,6},
        {9,22,9,0, 9,22,13,0,8},
        {0,5,6,0, 0,5,10,0,9},
        {10,21,12,0, 10,21,13,0,9},
        {15,16,9,0, 15,16,13,0,1},
        {11,18,3,0, 11,18,6,0,10},
        {12,17,3,0, 12,17,5,0,0},
        {1,4,17,6, 1,4,17,17,6},
        {1,4,28,45, 1,4,28,63,6},
        {21,27,17,30, 21,27,19,30,2},
        {15,17,17,6, 15,17,21,6,6},
        {0,26,20,5, 0,26,22,5,11},
        {0,26,22,5, 0,26,22,10,3},
        {0,6,20,5, 0,6,21,5,8},
        {0,16,26,38, 0,16,27,40,5},
        {18,20,17,17, 15,16,27,40,3},
        {6,10,6,0, 6,10,7,0,0}
    };
    unsigned count=lod>=2?4:lod?6:id?9:sizeof trim/sizeof *trim;
    if (!id && r->quality) {
        // Rear diffuser, recessed number plate, and distinct tail signatures.
        strip(s,&c,-20,20,3,-1,5,-1,51,0x18a5);
        strip(s,&c,-5,5,7,-1,10,-1,52,0xfffc);
        for (int i=-4;i<=4;i+=2)
            strip(s,&c,i,i+1,7,-1,9,-1,53,0x1085);
        for (int k=-1;k<=1;k+=2) {
            for (int i=6;i<21;i+=5)
                strip(s,&c,k*i,k*(i+1),1,-1,4,-1,54,0x6b6e);
            unsigned lamp=r->braking?0xffac:0xf964;
            strip(s,&c,7*k,22*k,10,-1,12,-1,55,lamp);
            if (model==1) strip(s,&c,k*18,k*21,10,0,20,5,56,lamp);
            if (model==2) strip(s,&c,k*5,k*21,13,0,14,0,56,0xff9a);
            if (!model) strip(s,&c,k*10,k*12,9,0,13,0,56,0x6004);
            strip(s,&c,k*22,k*24,7,0,15,0,52,ink);
            strip(s,&c,k*22,k*24,15,0,17,6,53,colors[3]);
            // Narrow bevel running along the roof and rear pillars.
            strip(s,&c,k*(shape[7][0]-2),k*shape[7][0],shape[6][1],shape[6][2],
                  shape[7][1],shape[7][2],22,colors[3]);
            if (r->load>.4f && r->elapsed%100<5 && r->cars[0].v>20)
                strip(s,&c,k*12,k*16,3,-3,5,-2,58,0xff66);
        }
        if (model==2) for (int i=0;i<5;i++)
            strip(s,&c,-15,15,17+i,27+3*i,18+i,28+3*i,26,0x1085);
    }
    for (int k=-1;k<=1;k+=2) {
        for (unsigned j=0;j<count;j++) {
            const int8_t *v=trim[j];
            if (model && (j==9 || j==10 || j==16 || j==17 ||
                (j>=12 && j<=15))) continue;
            unsigned layer=j<2?j:28+j;
            (j>=4 && id?finish_panel:panel)(s,project_car(&c,k*v[0],v[2],v[3],layer),
                    project_car(&c,k*v[1],v[2],v[3],layer),
                    project_car(&c,k*v[5],v[6],v[7],layer),
                    project_car(&c,k*v[4],v[6],v[7],layer),colors[v[8]]);
        }
        if (side!=k || fabsf(view)<1 || z>20) continue;
        for (int axle=17;axle<90;axle+=60) {
            for (int rim=0;rim<2;rim++) {
                int radius=rim?4:8;
                screen wheel[8];
                static const int8_t circle[]={-2,-1,1,2,2,1,-1,-2};
                for (int i=0;i<8;i++)
                    wheel[i]=project_car(&c,k*25,8+circle[i]*radius/2,
                                         axle+circle[(i+2)%8]*radius/2,(axle<40?20:11)+rim);
                if (rim && !id && r->quality) {
                    float phase=dist*3.1f;
                    int rad=(int)(4*gpu_sin(phase));
                    int off=(int)(4*gpu_cos(phase));
                    int xx=k*25+(axle>40?(int)(r->steer*2):0);
                    strip(s,&c,xx,xx+k,8-rad,axle-off,8+rad,axle+off,45,0xffff);
                }
                for (int i=1;i<7;i++)
                    triangle(s,wheel[0],wheel[i],wheel[i+1],rim?0x9515:0x0001,0);
            }
        }
    }
}
