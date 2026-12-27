/* Compare every projection and both raster planes to the original mesh. */
#include <assert.h>
#include <stdint.h>
#include <stdio.h>
#include "teapot_mesh.inc"
#include "utah_teapot.c"

int main(void)
{
    static teapot_t packed, reference;
    _Static_assert(COUNT(codes)==COUNT(vertices), "vertex count");
    for (unsigned ms=0;ms<8000;ms+=17) {
        float angle = ms * (6.2831853f / 8000.0f);
        float c = cosf(angle), s = sinf(angle);
        memset(&reference,0,sizeof reference);
        for (unsigned i=0;i<COUNT(vertices);i++) {
            const int16_t *v=vertices[i];
            float x=v[0]*c-v[1]*s, depth=v[0]*s+v[1]*c;
            reference.xy[i][0]=(int16_t)(160.5f+x*(42.0f/1024));
            reference.xy[i][1]=(int16_t)(96.5f-(v[2]*0.966f+depth*0.259f)*(42.0f/1024));
            reference.depth[i]=(int8_t)((depth*0.966f-v[2]*0.259f)/32);
        }
        for (unsigned i=0;i<COUNT(edges);i++) line(&reference,edges[i][0],edges[i][1]);
        teapot_project(&packed,ms);
        assert(!memcmp(&packed,&reference,sizeof reference));
    }
    printf("Teapot projection and raster matched, mesh %zu -> %zu bytes\n",
           sizeof vertices+sizeof edges,sizeof codes+sizeof offsets+sizeof points+sizeof other);
}
