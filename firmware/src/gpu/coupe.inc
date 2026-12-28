// Coordinates are in 4 cm steps, relative to the back of the car.
// The same camera and mesh serve the four drivers. Paint, heading,
// camera distance and suspension are independent for each car.
typedef struct {
    float x,y,z,sn,co,roll;
    unsigned depth;
} chassis;

static screen project_car(const chassis *c,int x,int y,int z,unsigned layer)
{
    float k=168/(c->z+z*c->co-x*c->sn);
    return (screen){160+k*(c->x+x*c->co+z*c->sn),
                    96+k*(c->y-.04f*y+x*c->roll),c->depth+layer};
}

// Mirror the two halves of the fascia, lights, wing and wheels. The
// painted strips are coplanar decals. Depth bias separates their layers.
static void vehicle(scene *s,float x,float y,float z,float yaw,int id)
{
    const race *r=s->user;
    if (z>68 || fabsf(x)>z+3) return;
    float sn=gpu_sin(yaw),co=gpu_cos(yaw);
    chassis c={x,y,z,sn*.04f,co*.04f,id?0:.0008f*r->steer,260000/z};
    static const uint16_t paint[]={0xfd43,0x1efc,0xfe44,0xb23f};
    unsigned body=paint[id],ink=tint(body,0x0804,16);
    unsigned colors[]={0x0804,ink,body,tint(body,0xffff,22),0x2112,0x455b,
        0x0846,0xffff,!id && r->skid?0xff40:0xf903,0xffd0,0x9494,0x2129};
    // Cross sections follow the diffuser, boot, glass, roof and bonnet.
    // Back-facing sides are discarded according to the actual viewpoint.
    static const int8_t profile[][4]={
        {21,3,0,0},{25,7,0,1},{25,15,0,2},{23,17,6,3},
        {22,17,17,2},{16,27,40,4},{16,28,45,5},
        {16,28,63,2},{22,16,79,4},{21,13,98,2}
    };
    // Camera-to-car vector in the car's local frame. Only the side
    // facing the camera may show wheels, even when the car is off-centre.
    float view=x*co-z*sn;
    int side=view<0?1:-1;
    screen l={0},b={0},bottom={0};
    for (unsigned j=0;j<sizeof profile/sizeof *profile;j++) {
        const int8_t *v=profile[j];
        unsigned layer=26-2*j;
        screen a=project_car(&c,-v[0],v[1],v[2],layer);
        screen d=project_car(&c,v[0],v[1],v[2],layer);
        screen low=project_car(&c,side*24,4,v[2],layer-1);
        if (j) {
            l.iz=b.iz=c.depth+layer;
            panel(s,l,b,d,a,colors[v[3]]);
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
    unsigned count=z>16?4:id?6:sizeof trim/sizeof *trim;
    for (int k=-1;k<=1;k+=2) {
        for (unsigned j=0;j<count;j++) {
            const int8_t *v=trim[j];
            unsigned layer=j<2?j:28+j;
            panel(s,project_car(&c,k*v[0],v[2],v[3],layer),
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
                for (int i=1;i<7;i++)
                    triangle(s,wheel[0],wheel[i],wheel[i+1],rim?0x9515:0x0001,0);
            }
        }
    }
}
