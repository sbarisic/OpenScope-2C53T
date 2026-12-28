// Gouraud color is interpolated in screen space. Apply diffuse light and
// fog once at each vertex, in 0..32 steps, before submitting the triangle.
uint16_t illuminate(uint16_t rgb,unsigned light,uint16_t fog,unsigned haze)
{
    if (light>32) light=32;
    if (haze>32) haze=32;
    return tint(tint(rgb,0,light),fog,32-haze);
}

void lit_triangle(scene *s,lit_point a,lit_point b,lit_point c,unsigned style)
{
    unsigned before=s->num;
    if (a.p.y>b.p.y) {lit_point tmp=a;a=b;b=tmp;}
    if (b.p.y>c.p.y) {lit_point tmp=b;b=c;c=tmp;}
    if (a.p.y>b.p.y) {lit_point tmp=a;a=b;b=tmp;}
    triangle(s,a.p,b.p,c.p,0,(style&(GPU_BLEND|GPU_NO_WRITE))|GPU_SHADED);
    if (before<s->num) {
        primitive *t=&s->tris[before];
        t->uv[0][0]=a.rgb;
        t->uv[1][0]=b.rgb;
        t->uv[2][0]=c.rgb;
    }
}

static uint16_t color_edge(const primitive *t,unsigned a,unsigned b,float y)
{
    float f=(y-t->v[a].y)/(t->v[b].y-t->v[a].y);
    return tint(t->uv[b][0],t->uv[a][0],(unsigned)(f*32+.5f));
}

static void lit_line(scene *s,packet *p,const primitive *t,float y,
                     screen left,screen right,int l,int r,bool swap)
{
    uint16_t a=color_edge(t,0,2,y);
    uint16_t b=y<t->v[1].y?color_edge(t,0,1,y):color_edge(t,1,2,y);
    if (swap) { uint16_t tmp=a;a=b;b=tmp; }
    float inv=1/(right.x-left.x);
    float start=(l+.5f-left.x)*inv;
    float end=(r-.5f-left.x)*inv;
    int x=tint(b,a,(unsigned)(start*32+.5f));
    int z=tint(b,a,(unsigned)(end*32+.5f));
    int n=r-l>1?r-l-1:1;
    int dr=((z>>11)-(x>>11))*2048/n;
    int dg=(((z>>5)&63)-((x>>5)&63))*1024/n;
    int db=((z&31)-(x&31))*2048/n;
    float dz=right.iz-left.iz;
    int step=(int)((end-start)*dz/n);
    if (!emit(p,0x5000,(uint16_t)dr,(uint16_t)dg,(uint16_t)db) ||
        !emit(p,0x6000,0,(uint16_t)step,0) ||
        !span(p,l,r,depth_word(left.iz+start*dz),x,t->style|GPU_DEPTH_SLOPE,0))
        s->skipped++;
}

static unsigned blend_key(const primitive *t)
{
    return (unsigned)(t->v[0].iz+t->v[1].iz+t->v[2].iz);
}
