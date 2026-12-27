/* Compare the previous marked gauge with the actual firmware on run means. */
#include <math.h>
#include <stdio.h>
#include "battery_filter.h"

int main(void)
{
    char line[256];
    if (!fgets(line,sizeof line,stdin)) return 1;
    unsigned run, mv, duration, count=0, seconds=0;
    double minute, squares[2]={0}, absolute[2]={0};
    const unsigned full=4016, mark=battery_capacity(full);
    puts("run,midpoint_min,original_pct,new_pct");
    while (fgets(line,sizeof line,stdin)) {
        if (sscanf(line,"%u,%lf,%u,%u",&run,&minute,&mv,&duration)!=4 ||
            !duration || mv>6000 || minute*60!=seconds+duration/2.0) return 1;
        unsigned old=(battery_capacity(mv)*100+mark/2)/mark;
        if (mv>=full) old=100+(mv-full+4)/8;
        else if (old>99) old=99;
        unsigned pct=battery_display_pct((battery_info_t){.mv=mv},full);
        printf("%u,%.2f,%u,%u\n",run,minute,old,pct);
        double target=100.0-minute/3.0;
        for (int i=0;i<2;++i) {
            double err=(i ? pct : old)-target;
            squares[i]+=duration*err*err;
            absolute[i]+=duration*fabs(err);
        }
        ++count;
        seconds+=duration;
    }
    if (count!=337 || seconds!=17310 || ferror(stdin)) return 1;
    for (int i=0;i<2;++i)
        fprintf(stderr,"%s: RMS %.3f, MAE %.3f percentage points\n",
                i ? "revised" : "original",sqrt(squares[i]/seconds),absolute[i]/seconds);
    return squares[1]>=squares[0] || squares[1]>seconds;
}
