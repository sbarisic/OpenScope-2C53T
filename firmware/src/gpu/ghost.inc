// The time trial owns no flash. The completed lap is visible only after
// the last distance mark and the normal checkpoint test both succeed.
static void begin_lap(race *r)
{
    ghost_bank *bank=r->ghosts;
    bank->next=1;
    bank->live.at[0]=0;
    bank->live.x[0]=(int8_t)(r->cars[0].x*16);
}

static void record_mark(race *r)
{
    ghost_bank *bank=r->ghosts;
    unsigned t=r->elapsed-r->lap_start;
    // Longer laps still count towards a finish. Never publish a wrapped time.
    if (t>UINT16_MAX) {bank->next=0;return;}
    unsigned i=bank->next;
    float d=r->cars[0].s-(r->lap-1)*TRACK;
    if (!i || i>=MARKS || d<2*i) return;
    // The car covers at most 0.59 m per tick. Reject discontinuous laps.
    if (d>=2*i+2) {bank->next=0;return;}
    bank->live.at[i]=(uint16_t)t;
    bank->live.x[i]=(int8_t)(r->cars[0].x*16);
    bank->next++;
}

// Interpolate time at the driver's distance and distance at the driver's
// time. Positive delta means the driver reached this point later.
static float chase(const race *r,float *x,int *delta)
{
    const ghost_lap *lap=&r->ghosts->best[r->course];
    unsigned t=r->elapsed-r->lap_start;
    float pos=clamp(r->cars[0].s-(r->lap-1)*TRACK,0,TRACK);
    unsigned i=pos>=TRACK?MARKS-2:(unsigned)pos/2;
    float then=lap->at[i]+(lap->at[i+1]-lap->at[i])*(pos*.5f-i);
    *delta=(t>99999?99999:(int)t)-(int)(then+.5f);
    if (t>=lap->at[MARKS-1]) return -1;
    unsigned lo=0,hi=MARKS-1;
    while (lo+1<hi) {
        unsigned mid=(lo+hi)/2;
        if (lap->at[mid]>t) hi=mid;
        else lo=mid;
    }
    float f=(float)(t-lap->at[lo])/(lap->at[hi]-lap->at[lo]);
    *x=(lap->x[lo]+f*(lap->x[hi]-lap->x[lo]))/16;
    return 2*(lo+f)-pos;
}

// A translucent pace car. Each row has only one body layer so the tint
// stays even. Opaque cars and scenery continue to own the depth buffer.
static void pace_car(scene *s,float x,float y,float scale,float depth)
{
    int w=scale;
    if (w<2) w=2;
    int side=w*2/3,l=x-w,r=x+w,base=y;
    unsigned flags=GPU_BLEND|GPU_NO_WRITE;
    rect(s,l,base-w/2-1,r,base,0x27ff,depth,flags);
    rect(s,x-side,base-w*4/5-2,x+side,base-w/2-1,0xafff,depth,flags);
    rect(s,l,base,r,base+1,0x97ff,depth,flags);
    rect(s,l,base-w/2,r-w*3/2,base-w/3+1,0xffff,depth+1,flags);
    rect(s,l+w*3/2,base-w/2,r,base-w/3+1,0xffff,depth+1,flags);
}
