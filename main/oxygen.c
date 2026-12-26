#include "oxygen.h"
#include <math.h>

enum { HALF=250, TOTAL=2*HALF };
typedef struct { float red, ir; } pair_t;
static pair_t samples[TOTAL];
static unsigned next, filled, estimate, wait;

void oxygen_reset(void)
{
    next=filled=estimate=wait=0;
}

// Remove a linear trend from each channel before comparing pulsatile RMS.
static float ratio(unsigned start)
{
    float r=0,i=0,rt=0,it=0,tt=0;
    for (int j=0;j<HALF;j++) {
        pair_t v=samples[(start+j)%TOTAL];
        float t=j-(HALF-1)*0.5f;
        r+=v.red; i+=v.ir;
        rt+=t*v.red; it+=t*v.ir; tt+=t*t;
    }
    r/=HALF; i/=HALF;
    float rr=0,ii=0,ri=0;
    for (int j=0;j<HALF;j++) {
        pair_t v=samples[(start+j)%TOTAL];
        float t=j-(HALF-1)*0.5f;
        float x=v.red-r-t*rt/tt, y=v.ir-i-t*it/tt;
        rr+=x*x; ii+=y*y; ri+=x*y;
    }
    float red_ac=sqrtf(rr/HALF)/r,ir_ac=sqrtf(ii/HALF)/i;
    if (red_ac<0.0005f || ir_ac<0.001f || red_ac>0.08f || ir_ac>0.08f ||
        ri<0.85f*sqrtf(rr*ii)) return 0;
    return red_ac/ir_ac;
}

unsigned oxygen_push(uint32_t red, uint32_t ir, unsigned bpm)
{
    if (red<1000 || ir<6000 || red>=262143 || ir>=262143) {
        oxygen_reset();
        return 0;
    }
    samples[next]=(pair_t){red,ir};
    next=(next+1)%TOTAL;
    if (filled<TOTAL) filled++;
    if (!bpm || filled<TOTAL) {
        estimate=wait=0;
        return 0;
    }
    if (wait) { wait--; return estimate; }
    wait=39;
    float a=ratio(next),b=ratio(next+HALF);
    estimate=0;
    if (!a || !b || fabsf(a-b)>0.10f) return 0;
    float q=(a+b)*0.5f;
    // Illustrative R curve only. The module and optical path are uncalibrated.
    if (q<0.4f || q>1.2f) return 0;
    float percent=(-45.060f*q+30.354f)*q+94.845f;
    if (percent>=70 && percent<=100) estimate=(unsigned)(percent+0.5f);
    return estimate;
}
