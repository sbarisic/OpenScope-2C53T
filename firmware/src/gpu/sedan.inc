// Loft the WMB body in metres. Doors, lamp clusters and glass stay
// continuous across the curved sections by sharing cropped texture UVs.
#define P(X,Y,Z) ((body_point){X,Y,Z})
static void skin(int tex,unsigned shade,float u,float v,float u1,float v1,
                 body_point a,body_point b,body_point c,body_point d)
{
    int id=hero.count;
    body_face(tex,shade,a,b,c,d);
    if(id==hero.count)return;
    corner *p=hero.panels[id].pt;
    for(int k=0;k<4;k++){
        p[k].u=(k==1 || k==2?u1:u)*p[k].q;
        p[k].v=(k<2?v:v1)*p[k].q;
    }
}

// Five contour rings from the upper crease down to the undertray.
// The end sections wrap from the centre of the car to the fender.
static body_point fascia(int end,int ring,int section)
{
    static const float depth[]={2.433f,2.447f,2.46f,2.457f,2.39f};
    static const float width[]={.862f,.914f,.927f,.918f,.878f};
    static const float high[]={1,.80f,.53f,.25f,0};
    static const float across[]={0,.43f,.77f,.936f,1};
    static const float setback[]={0,.009f,.044f,.122f,.267f};
    int j=abs(section);
    float crown=(end>0?.853f:1.04f)-.061f*across[j]*across[j];
    float y=.137f+high[ring]*(crown-.137f);
    return P((section<0?-1:1)*width[ring]*across[j],y,end*(depth[ring]-setback[j]));
}

static void sedan_end(int end,bool near,float lateral)
{
    // Keep the near-side return even when looking across the opposite
    // bumper. Culling the entire far end opens a hole below the lamp
    // when the camera passes the side view.
    static const float u[]={0,5,11,19,32,45,53,59,63.98f};
    static const float v[]={0,6.5f,15,24,31.98f};
    for(int k=-4;k<4;k++) {
        int j=k+4;
        bool wrap=(k<-2 && lateral<-.25f) || (k>=2 && lateral>.25f);
        if(near || wrap)for(int h=0;h<4;h++) {
            skin(end>0?10:11,32-(abs(k*2+1)>5?3:0)-(h==3?3:0),
                 u[j],v[h],u[j+1],v[h+1],fascia(end,h,k),fascia(end,h,k+1),
                 fascia(end,h+1,k+1),fascia(end,h+1,k));
        }
        body_point a=fascia(end,0,k),b=fascia(end,0,k+1);
        float z=end>0?1.30f:-1.64f;
        body_point c=P(b.x,1.003f-.051f*b.x*b.x,z),d=P(a.x,1.003f-.051f*a.x*a.x,z);
        body_point e=P(a.x,mixf(a.y,d.y,.57f)+.024f,mixf(a.z,z,.38f));
        body_point f=P(b.x,mixf(b.y,c.y,.57f)+.024f,mixf(b.z,z,.38f));
        int light=abs(2*k+1)>5?28:32;
        if(end<0) {
            // The silver deck and its rolled edge meet the curved lamp
            // fascia at the very same vertices, including both corners.
            if(abs(2*k+1)<=5) {
                body_point l=P(a.x,a.y+.026f,a.z+.074f);
                body_point r=P(b.x,b.y+.026f,b.z+.074f);
                if(k==-3)l=a;
                if(k==2)r=b;
                body_face(-0xef9e,light,a,b,r,l);
                a=l;b=r;
            }
            body_face(-0xc658,light,a,b,f,e);
            body_face(-0xbdf8,light,e,f,c,d);
        } else {
            skin(8,light-2,u[j],0,u[j+1],10,a,b,f,e);
            skin(8,light,u[j],10,u[j+1],31.98f,e,f,c,d);
        }
    }
}

static body_point belt(int side,int j,int h)
{
    static const float z[]={0,-1.64f,-1.27f,-.89f,.15f,.92f,1.30f,1.61f,0};
    static const float x[]={.862f,.928f,.944f,.923f,.89f};
    static const float y[]={.972f,.871f,.61f,.247f,.137f};
    if(!j || j==8)return fascia(j?1:-1,h,4*side);
    bool flare=j<=2 || j>=6;
    float w=x[h]+(flare && (h==1 || h==2)?.014f:0);
    float top=.972f-.016f*z[j]-(j==7?.056f:0);
    return P(w*side,h?y[h]:top,z[j]);
}
static void sedan_side(int side,bool visible)
{
    static const float u[]={0,8,13.4f,19,34,45,50.4f,55.55f,63.98f};
    static const float v[]={0,5,15,27,31.98f};
    for(int j=0;j<8;j++){
        for(int h=0;h<(visible?4:1);h++){
            int light=h==0?32:h==1?30:h==2?28:26;
            skin(9,light-(j==0 || j==7?2:0),u[j],v[h],u[j+1],v[h+1],
                 belt(side,j,h),belt(side,j+1,h),belt(side,j+1,h+1),belt(side,j,h+1));
        }
    }
    // A convex shoulder covers the gaps between hood, A pillar and wing.
    for(int j=0;j<2;j++){
        int k=j?1:-1;
        body_point a=fascia(k,0,4*side);
        float z=j?1.30f:-1.64f;
        body_point mid=P(a.x,mixf(a.y,.965f,.57f)+.024f,mixf(a.z,z,.38f));
        body_face(-0xbdf7,31,a,mid,P(.862f*side,.965f,z),belt(side,j?7:1,0));
    }
    // Rear quarter window kick, black B pillar and two mirrors.
    body_face(-0x18a3,32,P(.711f*side,1.425f,-.28f),P(.711f*side,1.425f,-.18f),
              P(.889f*side,.966f,-.16f),P(.889f*side,.966f,-.27f));
    body_face(-0xb594,32,P(.88f*side,1.10f,.92f),P(1.09f*side,1.13f,.87f),
              P(1.08f*side,1.038f,.73f),P(.889f*side,1.015f,.73f));
    body_face(-0x2925,32,P(1.09f*side,1.13f,.87f),P(1.07f*side,1.117f,.62f),
              P(1.05f*side,1.013f,.62f),P(1.08f*side,1.038f,.73f));
}

// Canopy stations from the lower rear glass to the base of the windscreen.
// Split both glass surfaces at the roof tangents and curve the roof across
// the car. The outermost edge is also the side window's upper boundary.
static body_point canopy(int j,int across)
{
    static const float z[]={-1.64f,-1.27f,-.89f,-.58f,.10f,.42f,.79f,1.30f};
    static const float y[]={1.003f,1.237f,1.415f,1.465f,1.46f,1.41f,1.25f,1.003f};
    static const float w[]={.862f,.782f,.728f,.719f,.725f,.733f,.794f,.862f};
    float x=across*w[j]*.5f;
    return P(x,y[j]-.051f*x*x,z[j]);
}
static void cabin(void)
{
    static const float height[]={31.98f,15,0,0,0,0,14,31.98f};
    for(int j=0;j<7;j++)for(int k=-2;k<2;k++){
        body_point a=canopy(j,k),b=canopy(j,k+1),c=canopy(j+1,k+1),d=canopy(j+1,k);
        unsigned light=k==-2 || k==1?29:32;
        if(j>=2 && j<5)
            body_face(j==2?-0xb5b7:j==3?-0xd69b:-0xbdd8,light,a,b,c,d);
        else skin(12,light,15.99f*(k+2),height[j],15.99f*(k+3),height[j+1],a,b,c,d);
    }
    for(int side=-1;side<=1;side+=2){
        for(int j=0;j<7;j++){
            body_point a=canopy(j,side*2),b=canopy(j+1,side*2);
            body_point c=P(.871f*side,.972f-.016f*b.z,b.z),d=P(.871f*side,.972f-.016f*a.z,a.z);
            if(!j)body_face(-0xbdd8,32,a,b,c,d);
            else skin(15,32,(a.z+1.27f)*24.89f,0,(b.z+1.27f)*24.89f,0,
                      a,b,c,d);
            // Slanted ends crop the tops of the window texture.
            if(j){
                corner *pt=hero.panels[hero.count-1].pt;
                for(int n=0;n<4;n++){
                    float y=n<2?(n?b.y:a.y):.955f;
                    pt[n].v=clamp((1.442f-y)*65,0,31.98f)*pt[n].q;
                }
            }
        }
        body_face(-0xce39,32,canopy(1,side*2),canopy(2,side*2),
                  P(.836f*side,1.133f,-1.065f),P(.886f*side,.99f,-.959f));
        body_face(-0x9cf4,32,P(.873f*side,.99f,-1.27f),canopy(1,side*2),
                  P(.886f*side,.99f,-.959f),P(.873f*side,.99f,-1.27f));
    }
    // Small roof aerial and rear brake strip.
    body_face(-0x8c93,32,P(-.04f,1.53f,-.80f),P(.04f,1.53f,-.8f),
              P(.06f,1.43f,-.64f),P(-.06f,1.43f,-.64f));
    body_face(road.brake?-0xfa22:-0x78a4,32,P(-.24f,1.403f,-.94f),P(.24f,1.403f,-.94f),
              P(.24f,1.38f,-.97f),P(-.24f,1.38f,-.97f));
}

static void sedan_wheels(const race *r,int side,bool visible)
{
    float w=.94f*side;
    for(int j=-1;j<=1;j+=2){
        float m=j*1.445f,b=.968f*side,turn=j>0?.33f*r->car.rack:0;
        float t=clamp(r->car.wheel[(side>0)+2*(j<0)].travel,-.08f,.08f);
        if(visible) {
            body_face(13,32,P(b-turn,.7f+t,m-.36f),P(b+turn,.7f+t,m+.36f),
                      P(b+turn,t,m+.36f),P(b-turn,t,m-.36f));
            // Body-colour wheel arch with a dark return into the wheel well.
            body_point prev={0},lip={0};
            for(int n=0;n<=10;n++){
                float angle=n*.31415926f,sn=gpu_sin(angle),cs=gpu_cos(angle);
                body_point a=P(.967f*side,.338f+.421f*sn,m+.42f*cs);
                body_point e=P(.978f*side,.338f+.377f*sn,m+.377f*cs);
                if(n)body_face(-0xb5d8,20+12*sn,prev,a,e,lip);
                prev=a;lip=e;
            }
        }
        body_face(-0x0862,32,P(.68f*side,.33f+t,m+j*.28f),P(b+turn,.33f+t,m+j*.28f),
                  P(b+turn,t,m+j*.28f),P(.68f*side,t,m+j*.28f));
    }
    float kick=.012f*r->cars[0].v*(.6f+.24f*gpu_sin(r->elapsed*.4f+side));
    body_face(-0x1826,32,P(.69f*side,.33f,-1.83f),P(w,.33f,-1.83f),
              P(w,.02f+kick*.25f,-1.83f-kick),P(.69f*side,.02f+kick*.25f,-1.83f-kick));
}

static void sedan_setup(const race *r)
{
    float lateral=hero.distance*hero.sn-hero.x*hero.cs;
    float longitudinal=hero.distance*hero.cs+hero.x*hero.sn;
    for(int i=-1;i<=1;i+=2){
        bool visible=i*lateral>.25f;
        sedan_end(i,i==(longitudinal>=0?-1:1),lateral);
        sedan_side(i,visible);
        sedan_wheels(r,i,visible);
    }
    cabin();
}
#undef P
