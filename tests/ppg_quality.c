// Deterministic bench signals. Scores describe these signals, not clinical accuracy.
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <assert.h>
#include "pulse_rate.h"
#include "oxygen.h"

static unsigned rng=11;
static double noise(void)
{
    rng=1664525u*rng+1013904223u;
    return (rng>>8)/8388608.0-1.0;
}

int main(void)
{
    const char *names[]={"drift","weak","uneven beats","motion","noise","flat","inverted","step"};
    for(int scenario=0;scenario<8;scenario++){
        pulse_reset();
        oxygen_reset();
        unsigned hr=0,o=0;
        int total=0,hits=0,good=0,bad=0;
        double phase=0;
        for(int i=0;i<3000;i++){
            double t=i*.01;
            double rate=scenario==2?78+4*sin(1.8*t):78;
            phase+=rate*6.283185307/6000;
            double wave=sin(phase)+.25*sin(2*phase+.4);
            double resp=sin(1.23*t);
            double amp=scenario==1?.0018:.006;
            double x=amp*wave,y=x*.6;
            if(scenario==0){x+=.014*resp;y+=.012*resp;}
            if(scenario==2){x*=1+.28*resp;y*=1+.28*resp;}
            if(scenario==3 && i%400<12){y+=.012*noise();}
            if(scenario==4){x=.012*noise();y=.012*noise();}
            if(scenario==5 || (scenario==7 && i>=1500)) x=y=0;
            if(scenario==6) y=-y;
            int ir=110000*(1+x)+(scenario==5?0:45*noise());
            int red=97000*(1+y)+(scenario==5?0:45*noise());
            hr=pulse_push(ir);
            o=oxygen_push(red,ir,hr);
            if(i<600 || i%40 || (scenario==7 && i<1750)) continue;
            total++;
            hits+=abs((int)hr-78)<=5;
            good+=o>=95 && o<=99;
            bad+=o && !(o>=95 && o<=99);
        }
        printf("%-15s n=%d HR_ok=%d O2_ok=%d O2_outside=%d final=%u/%u\n",
               names[scenario],total,hits,good,bad,hr,o);
#ifndef BASELINE
        if(scenario<3) {assert(hits>=total*9/10);assert(good>=total*9/10);}
        if(scenario==3) assert(!bad);
        if(scenario>=4) assert(!good && !bad);
        if(scenario==4 || scenario==5 || scenario==7) assert(!hits && !hr);
        assert(!pulse_push(0) && !oxygen_push(0,0,hr));
#endif
    }
}
