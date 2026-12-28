// North stays up on this map. The arrow shows player heading and the
// remaining beacons flash gold. Hide the scene behind opaque overlays.
static void radar(scene *s,packet *p,int row,const island *v)
{
    if (row<179 || row>232) return;
    bar(s,p,7,61,65535,0x0846);
    int dy=row-206;
    if (dy<-24 || dy>=24) return;
    int z=23-dy;
    bar(s,p,10,58,65535,0x1254);
    if (v->east[z]>v->west[z]) bar(s,p,10+v->west[z],10+v->east[z],65535,0x3c8c);
    // Each landmark remains visible at its actual map coordinates.
    for (int i=0;i<SHARDS;i++) {
        int x=v->goal[i][0],h=v->goal[i][1];
        if (v->material[h][x]==3 && abs(z-h)<=1)
            bar(s,p,9+x,12+x,65535,(v->ticks/33&1)?0xff20:0xfff3);
    }
    int x=10+(int)v->x,h=(int)v->z;
    for (int k=1;k<=5;k++) {
        int a=x+(int)(v->sn*k),b=h+(int)(v->co*k);
        if (b==z) bar(s,p,a,a+2,65535,0xf988);
    }
    if (abs(z-h)<=1) bar(s,p,x-1,x+2,65535,0xffff);
}
