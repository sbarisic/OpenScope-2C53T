// Road furniture lives at fixed stations along each 1,480 m loop.
// Sectors repeat at the lap boundary. Their forecasts include the camera's
// 128 m lookahead, so no asset transfer is required mid-sector.
typedef struct { int16_t x,y,w; uint16_t z; } rail_joint;
// The mesh is a right arrow. Mirror it for left turns and place it
// outside the bend. Its three depth layers also separate the post.
static void chevron(scene *s,float x,float y,float z,float focal,int turn)
{
    enum { N=sizeof marker_points/sizeof *marker_points };
    screen v[N];
    const race *r=s->user;
    unsigned color[]={0x6bb2,0x1085,r->course?0xff67:0x5fff};
    x-=turn*6.65f;
    if (fabsf(x)>z+1) return;
    for (unsigned i=0;i<N;i++) {
        const int16_t *pt=marker_points[i];
        float f=focal/(z+.01f*pt[2]);
        v[i]=(screen){160+(x+turn*.01f*pt[0])*f,road.horizon+(y-.01f*pt[1])*f,1};
    }
    for (unsigned i=0;i<sizeof marker_faces/sizeof *marker_faces;i++) {
        const uint8_t *t=marker_faces[i];
        screen a=v[t[0]],b=v[t[1]],c=v[t[2]];
        a.iz=b.iz=c.iz=1380-(unsigned)z+t[3];
        triangle(s,a,b,c,color[t[3]],GPU_DECAL);
    }
}

static void railing(scene *s,rail_joint front,rail_joint back,int side,int n)
{
    const race *r=s->user;
    float a=front.w*.062f,b=back.w*.062f;
    float x=front.x+side*front.w*1.21f,u=back.x+side*back.w*1.21f;
    if ((x<0 && u<0) || (x>=320 && u>=320)) return;
    float y=front.y-side*front.w*curvature(r,n-6)*3.f;
    float v=back.y-side*back.w*curvature(r,n)*3.f;
    unsigned depth=front.z;
    unsigned body=r->course==2?0x4248:r->course?0x8248:0x20ee;
    unsigned edge=r->course==2?0xc617:r->course?0xff2e:side==1?0x3eff:0xfa76;
    for (int i=0;i<2;i++) {
        float h=i?2.45f:1.9f;
        float bottom=i?1.9f:.5f;
        finish_panel(s,(screen){x,y-a*h,depth},(screen){u,v-b*h,depth},
                     (screen){u,v-b*bottom,depth},(screen){x,y-a*bottom,depth},
                     i?edge:body);
    }
    if (front.w>17) {
        rect(s,x-a*.3f,y-2.6f*a,x+a*.3f+1,y+1,0x420f,depth+1,0);
        rect(s,x-a*.3f,y-2.6f*a,x+a*.3f+1,y-2*a+1,n%20?edge:0xffff,depth+2,0);
    }
}

static void overpass(scene *s,float x,float y,float z)
{
    const race *r=s->user;
    float k=road.lens/z,h=road.lens/(z+6),cx=160+x*k,cy=road.horizon+(y-5.8f)*k;
    float far=road.horizon+(y-5.8f)*h;
    unsigned c=r->course?0xb349:0x228f;
    unsigned light=r->course?0xff49:0x77ff;
    finish_panel(s,(screen){0,cy,620},(screen){320,cy,620},
                 (screen){320,far,620},(screen){0,far,620},r->course?0x6106:0x0846);
    rect(s,0,cy-1.6f*k,320,cy,c,630,0);
    rect(s,0,cy-1.6f*k,320,cy-1.38f*k+1,light,631,0);
    rect(s,0,cy-.35f*k,320,cy,0x1829,632,0);
    for (int i=-1;i<=1;i+=2) {
        float l=cx+i*6.6f*k;
        rect(s,l,cy,l+i*.9f*k,road.horizon+y*k,0x190b,633,0);
        rect(s,l,cy,l+i*.27f*k,road.horizon+y*k,c,634,0);
        for (int j=0;j<4;j++) {
            float t=cx+i*(j*2+1)*k;
            rect(s,t,cy-1.1f*k,t+i*k,cy-.68f*k,light,635,0);
        }
    }
}

// Screen-space particles come from a ring of world-space emissions. No
// random choices are made while drawing, including a lower cost row retry.
static void trail(scene *s,float camera,float focal)
{
    const race *r=s->user;
    const car *p=r->cars;
    if (!r->quality || s->num>880) return;
    for (int j=0;j<16;j++) if (r->rubber[j].age) {
        float z=6.4f+r->rubber[j].s-p->s;
        if (z<4) continue;
        float k=focal/z;
        float y=road.horizon+3*k;
        for (int i=-1;i<=1;i+=2) {
            float x=160+(r->rubber[j].x+i*.81f-camera)*k;
            rect(s,x-k*.12f,y,x+k*.12f,y+14,0x18a5,12,0);
        }
    }
    for (int j=0;j<24;j++) if (r->spray[j].age) {
        unsigned kind=r->spray[j].kind;
        float age=(48-r->spray[j].age)*.021f;
        float z=5.1f+(r->spray[j].s-p->s)*.16f;
        if (z<2.5f) continue;
        float k=focal/z;
        float x=160+(r->spray[j].x-camera+(j&1?1:-1)*age*(1+(j%4)*.26f))*k;
        float y=road.horizon+(2.85f-age*(1.6f+(j%3)*.51f))*k;
        float size=kind==2?1.25f:1+age*7;
        unsigned tinting=kind==2?0xff26:kind==1?0xe50c:0x8c79;
        if (x<0 || x>320 || y<24 || y>212) continue;
        triangle(s,(screen){x-size,y,58000},(screen){x+size,y+size,58000},
                 (screen){x,y-size,58000},tint(tinting,0x422c,32-(unsigned)(age*25)),GPU_DECAL);
    }
}
