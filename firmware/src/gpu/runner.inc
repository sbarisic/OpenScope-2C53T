// Palm Quay's over-shoulder camera never looks at the actor head-on.
// Sweep a bevelled back and sides between animated joints. All pieces use
// the same per-scanline depth buffer as the car, with no texture fetch.
static void segment(body_point a,float aw,float ad,body_point b,float bw,float bd,int color)
{
    static const float outline[][2]={{-1,.7f},{-1,-.38f},{-.59f,-1},{.59f,-1},{1,-.38f},{1,.7f}};
    static const unsigned sun[]={23,29,25,20,16};
    body_point top={0},bottom={0};
    for(int i=0;i<6;i++){
        float x=outline[i][0],z=outline[i][1];
        body_point u={a.x+x*aw,a.y,a.z+z*ad},l={b.x+x*bw,b.y,b.z+z*bd};
        if(i)body_face(-color,sun[i-1],top,u,l,bottom);
        top=u;bottom=l;
    }
    body_face(-color,32,(body_point){a.x-aw,a.y,a.z-ad*.52f},
        (body_point){a.x+aw,a.y,a.z-ad*.52f},(body_point){a.x+aw,a.y,a.z+ad*.7f},
        (body_point){a.x-aw,a.y,a.z+ad*.7f});
}

#define JOINT(X,Y,Z) ((body_point){(X),(Y),(Z)})
static void runner(const city *v,float yaw)
{
    road.sedan=1; // disable the compact car's wheel clearance offset
    hero_prepare(&v->motor,-.48f,1.87f,2.95f,yaw);
    hero.top=0;hero.bottom=240;
    float run=fminf(1,fabsf(v->speed)/7);
    float phase=v->walk_phase;
    float swing=gpu_sin(phase)*run,lean=.16f*run;
    float breathe=gpu_sin((float)(v->ticks%300)*.020944f);
    float bounce=.035f*fabsf(swing)+.006f*breathe;
    float hip=.90f+bounce,shoulder=1.48f+bounce-.08f*run;
    float twist=.08f*swing+v->stance*.07f;
    float load=v->reload?gpu_sin(v->reload*3.141593f/(v->weapon?150:105)):0;
    float kick=v->muzzle/7.f;
    float aim=v->stance*(1-.5f*load);
    enum { JEANS=0x4370, SKIN=0xed2d, SHIRT=0x3e97, COLLAR=0x2694, HAIR=0x3984 };
    // Stretch the footprint along the stride.
    for(int k=0;k<4;k++){
        int dx=(k==0 || k==3)?-18:18;
        hero.footprint[k]=(screen){130+dx+(k<2?5:0),k<2?216+15*fabsf(swing):201-10*fabsf(swing),0};
    }
    for(int i=-1;i<=1;i+=2){
        float x=i*.108f,d=i*swing;
        float lift=fmaxf(0,-i*gpu_cos(phase))*run;
        body_point thigh=JOINT(x,hip+.05f,0);
        body_point knee=JOINT(x+.014f*i,.51f+.16f*lift,d*.24f+.065f+.24f*lift);
        body_point ankle=JOINT(x,.108f+.27f*lift,d*.39f-.17f*lift);
        segment(thigh,.102f,.136f,knee,.083f,.102f,JEANS);
        segment(knee,.084f,.105f,ankle,.072f,.076f,0x3aea);
        segment(ankle,.078f,.087f,JOINT(x,ankle.y-.066f,ankle.z+.07f),.085f,.17f,0x2107);
        segment(JOINT(x,ankle.y-.066f,ankle.z+.07f),.086f,.17f,
                JOINT(x,ankle.y-.1f,ankle.z+.07f),.09f,.17f,0xffdc);
    }
    segment(JOINT(0,hip+.07f,0),.202f,.15f,JOINT(0,hip-.055f,0),.203f,.14f,0x2528);
    segment(JOINT(0,hip+.09f,0),.2f,.15f,JOINT(0,hip+.033f,0),.21f,.16f,0x2104);
    segment(JOINT(0,shoulder-.06f,lean),.237f,.15f,JOINT(0,hip+.08f,0),.192f,.158f,SHIRT);
    segment(JOINT(0,shoulder+.035f,lean),.153f,.098f,JOINT(0,shoulder-.066f,lean),.24f,.16f,COLLAR);
    segment(JOINT(0,shoulder+.12f,lean),.082f,.08f,JOINT(0,shoulder+.023f,lean),.09f,.10f,SKIN);
    // Folded collar, contrast seam and offset messenger strap.
    body_face(-0xe755,30,JOINT(-.21f,shoulder-.09f,lean-.16f),JOINT(.21f,shoulder-.09f,lean-.16f),
        JOINT(.21f,shoulder-.11f,lean-.17f),JOINT(-.21f,shoulder-.11f,lean-.17f));
    body_face(-0x2145,30,JOINT(.10f,shoulder+.02f,lean-.145f),JOINT(.16f,shoulder+.02f,lean-.145f),
        JOINT(-.105f,hip+.08f,-.176f),JOINT(-.17f,hip+.08f,-.176f));
    // Leather satchel at the end of the strap.
    segment(JOINT(-.13f,hip+.22f,-.176f),.12f,.045f,JOINT(-.13f,hip+.04f,-.18f),.117f,.05f,0x5226);
    segment(JOINT(-.13f,hip+.22f,-.19f),.12f,.048f,JOINT(-.13f,hip+.15f,-.19f),.12f,.056f,0x946a);
    body_face(-0xfeca,31,JOINT(-.15f,hip+.18f,-.25f),JOINT(-.11f,hip+.18f,-.25f),
        JOINT(-.11f,hip+.13f,-.25f),JOINT(-.15f,hip+.13f,-.25f));
    float head=shoulder+.078f,tilt=lean+.035f+.07f*load;
    segment(JOINT(0,head+.17f,tilt),.115f,.118f,JOINT(0,head,tilt),.093f,.092f,SKIN);
    segment(JOINT(0,head+.194f,tilt),.125f,.142f,JOINT(0,head+.051f,tilt),.105f,.122f,0x21a5);
    segment(JOINT(0,head+.236f,tilt),.09f,.102f,JOINT(0,head+.19f,tilt),.127f,.144f,HAIR);
    for(int i=-1;i<=1;i+=2){
        segment(JOINT(.111f*i,head+.13f,tilt-.04f),.024f,.026f,
                JOINT(.112f*i,head+.069f,tilt-.041f),.021f,.029f,SKIN);
        float x=i*.234f;
        body_point joint=JOINT(x,shoulder-.035f,lean+i*twist);
        body_point elbow=JOINT(x*1.35f,shoulder-.321f+.14f*aim,lean-i*(1-aim)*swing*.25f+.2f*aim);
        body_point cuff=JOINT((joint.x+elbow.x)*.5f,(joint.y+elbow.y)*.5f,(joint.z+elbow.z)*.5f);
        body_point hand=JOINT(x*1.4f+aim*(i>0?.05f:.46f),elbow.y-.236f+.40f*aim+.06f*kick+.12f*load,
                              elbow.z+.13f+.18f*aim+.08f*run-.09f*kick);
        segment(joint,.085f,.099f,cuff,.081f,.094f,SHIRT);
        segment(cuff,.082f,.094f,JOINT(cuff.x,cuff.y-.025f,cuff.z),.082f,.094f,0xff57);
        segment(cuff,.071f,.086f,elbow,.056f,.062f,SKIN);
        segment(elbow,.064f,.067f,hand,.047f,.052f,SKIN);
        segment(hand,.057f,.055f,JOINT(hand.x,hand.y-.085f,hand.z),.052f,.05f,SKIN);
        if(i>0){
            float barrel=v->weapon?.29f:.16f;
            segment(JOINT(hand.x,hand.y+.065f,hand.z+barrel*.28f),.042f,barrel,
                    JOINT(hand.x,hand.y-.023f,hand.z+barrel*.28f),.042f,barrel,0x4269);
            segment(hand,.039f,.046f,JOINT(hand.x,hand.y-.14f,hand.z-.035f),.033f,.048f,0x18e4);
        }
    }
}
#undef JOINT
