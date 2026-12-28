#include "voxel.h"
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>

// Walkable routes only. No jump, digging or proximity shortcuts.
static int walk_height(const island *v,int x,int z)
{
    return v->height[z][x]-(v->material[z][x]==3 ? 3 : 0);
}

static unsigned connected(const island *v)
{
    unsigned char seen[MAP][MAP]={0};
    unsigned pending[MAP*MAP];
    unsigned front=0,back=0,found=0;
    int x=(int)v->x,z=(int)v->z;
    pending[back++]=z*MAP+x;
    seen[z][x]=1;
    while (front<back) {
        unsigned cell=pending[front++];
        int cx=cell%MAP,cz=cell/MAP;
        if (v->material[cz][cx]==3) found++;
        for (int d=0;d<4;d++) {
            int nx=cx+(d==0)-(d==1);
            int nz=cz+(d==2)-(d==3);
            if (nx<1 || nx>=MAP-1 || nz<1 || nz>=MAP-1 || seen[nz][nx]) continue;
            if (abs(walk_height(v,nx,nz)-walk_height(v,cx,cz))>1) continue;
            pending[back++]=nz*MAP+nx;
            seen[nz][nx]=1;
        }
    }
    return found;
}

int main(int argc,char **argv)
{
    static island v;
    unsigned disconnected=0,total=argc>1?(unsigned)atoi(argv[1]):4096;
    if (!total || total>1000000) return 2;
    for (unsigned seed=1;seed<=total;seed++) {
        voxel_begin(&v,seed);
        if (connected(&v)!=SHARDS) disconnected++;
    }
    printf("Islands with a beacon lacking a walkable path: %u / %u\n",disconnected,total);
    return disconnected!=0;
}
