// One repeat-wrapped 32x32 indexed texture. A caller supplies unpacked
// 4-bit entries. Invalid indices leave the previous binding untouched.
bool texture(scene *s,const uint16_t *palette,const uint8_t *pixels)
{
    if (!palette || !pixels) return false;
    for (unsigned i=0;i<1024;i++) if (pixels[i]>15) return false;
    for (unsigned i=0;i<256;i++) {
        const uint8_t *p=pixels+4*i;
        s->atlas[64+i]=p[0]|(p[1]<<4)|(p[2]<<8)|(p[3]<<12);
    }
    memcpy(s->atlas+TEX_PALETTE,palette,32);
    s->indexed=true;
    return true;
}

void texture_packet(const scene *s,packet *p,unsigned chunk)
{
    memset(p,0,sizeof *p);
    if (s->materials && chunk<GPU_UPLOADS) {
        for (unsigned i=chunk*64;i<(chunk+1)*64;i++)
            emit(p,i<1024?0x1000:0x3100,i<1024?i:i-1024,
                 s->verge && i>=768 && i<1024?s->verge[i-768]:s->materials[i],0);
        p->check=wire_crc(p,p->used);
        return;
    }
    if (!s->indexed || chunk>=4) return;
    for (unsigned i=chunk*68;i<(chunk+1)*68;i++)
        emit(p,i<256?0x1000:0x3000,i&255,s->atlas[i<256?64+i:TEX_PALETTE+i-256],0);
    p->check=wire_crc(p,p->used);
}

void mesh_face(scene *s,mesh_vertex a,mesh_vertex b,mesh_vertex c,float horizon,unsigned style)
{
    if (!s->indexed) { s->skipped++;return; }
    mesh_vertex in[3]={a,b,c},out[4];
    unsigned n=0;
    for (unsigned i=0;i<3;i++) {
        mesh_vertex f=in[i],g=in[(i+1)%3];
        if (!(fabsf(f.u)<127 && fabsf(f.v)<127 && fabsf(f.p.z)<65536)) {
            s->skipped++;return;
        }
        if (f.p.z>=1) out[n++]=f;
        if ((f.p.z>=1)!=(g.p.z>=1)) {
            float t=(1-f.p.z)/(g.p.z-f.p.z);
            out[n++]=(mesh_vertex){{f.p.x+t*(g.p.x-f.p.x),f.p.y+t*(g.p.y-f.p.y),1},
                                    f.u+t*(g.u-f.u),f.v+t*(g.v-f.v)};
        }
    }
    screen projected[4];
    for (unsigned i=0;i<n;i++) {
        vec3 p=out[i].p;
        projected[i]=(screen){160+168*p.x/p.z,horizon-168*p.y/p.z,65000/p.z};
    }
    for (unsigned i=2;i<n;i++) {
        unsigned before=s->num;
        triangle(s,projected[0],projected[i-1],projected[i],0,GPU_INDEXED|(style&(GPU_BLEND|GPU_NO_WRITE|GPU_MASK)));
        if (s->num==before) continue;
        primitive *t=&s->tris[before];
        for (unsigned j=0;j<3;j++)
            for (unsigned k=0;k<n;k++)
                if (projected[k].x==t->v[j].x && projected[k].y==t->v[j].y) {
                    t->uv[j][0]=(int)(out[k].u*256);
                    t->uv[j][1]=(int)(out[k].v*256);
                    break;
                }
    }
}

typedef struct {float u,v;} coord;
static coord uv_edge(const primitive *t,unsigned a,unsigned b,float y)
{
    float k=(y-t->v[a].y)/(t->v[b].y-t->v[a].y);
    float i=(1-k)*t->v[a].iz,j=k*t->v[b].iz;
    return (coord){i*t->uv[a][0]+j*t->uv[b][0],i*t->uv[a][1]+j*t->uv[b][1]};
}

static coord project_uv(coord a,coord b,float t,float z)
{
    return (coord){(a.u+t*(b.u-a.u))/z,(a.v+t*(b.v-a.v))/z};
}

static inline int fixed_round(float x)
{
    return (int)(x+copysignf(.5f,x));
}

// Re-evaluate the perspective divide at each segment boundary. Limit
// slopes to the last covered sample instead of extrapolating past it.
static void material_line(scene *s,packet *p,const primitive *t,float y,
                          screen left,screen right,int l,int r,bool swap)
{
    coord a=uv_edge(t,0,2,y),b=y<t->v[1].y?uv_edge(t,0,1,y):uv_edge(t,1,2,y);
    if (swap) { coord tmp=a;a=b;b=tmp; }
    float inv=1/(right.x-left.x);
    float dz=(right.iz-left.iz)*inv;
    // The numerator of the change in each perspective coordinate is
    // linear in the span length. Hoist it to avoid speculative divides.
    float slope_u=b.u*left.iz-a.u*right.iz;
    float slope_v=b.v*left.iz-a.v*right.iz;
    float curve=fmaxf(fabsf(slope_u),fabsf(slope_v))*inv*fabsf(dz);
    for (int end;l<r;l=end) {
        float offset=l+.5f-left.x;
        float z=left.iz+dz*offset;
        int n=r-l>48?47:r-l-1;
        while (n>1) {
            float far=z+n*dz;
            // Bound chord error by |change in UV| * |change in 1/Z|
            // divided by 4 * min(1/Z). The 8.8 budget is 40/256 texel
            // before rounding. Split long spans only on tilted faces.
            if (curve*n*n<=160*z*far*fminf(z,far)) break;
            n/=2;
        }
        coord u=project_uv(a,b,offset*inv,z);
        coord v=project_uv(a,b,(offset+n)*inv,z+n*dz);
        end=l+n+1;
        int sx=n?fixed_round((v.u-u.u)/n):0;
        int sy=n?fixed_round((v.v-u.v)/n):0;
        int step=n?(int)dz:0;
        if (!emit(p,0x4000,(uint16_t)fixed_round(u.u),(uint16_t)sx,(uint16_t)fixed_round(u.v)) ||
            !emit(p,0x6000,(uint16_t)sy,(uint16_t)step,0) ||
            !span(p,l,end,depth_word(z),0,t->style|GPU_DEPTH_SLOPE,0)) {
            s->skipped++;return;
        }
    }
}
