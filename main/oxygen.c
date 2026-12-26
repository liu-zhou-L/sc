#include "oxygen.h"
#include <math.h>

// At 100 Hz, retain five seconds of paired optical counts.
enum { TOTAL=500, MAX_BEATS=9 };
typedef struct { float red, ir; } pair_t;
static pair_t samples[TOTAL];
static unsigned next, filled, estimate, wait, previous_red;

void oxygen_reset(void)
{
    next=filled=estimate=wait=previous_red=0;
}

static pair_t average(unsigned index)
{
    pair_t a={0};
    for (unsigned j=0;j<5;j++) {
        pair_t v=samples[(next+index+j)%TOTAL];
        a.red+=v.red;
        a.ir+=v.ir;
    }
    return (pair_t){a.red*.2f,a.ir*.2f};
}

// A centered second difference suppresses slow drift. Use the same filter
// on both channels, with spacing derived from the detected IR period.
static float ratio(unsigned start,unsigned period,unsigned spacing)
{
    float r=0,i=0,rr=0,ii=0,ri=0;
    for (unsigned j=start;j<start+period;j++) {
        pair_t l=average(j-spacing),m=average(j),h=average(j+spacing);
        float x=m.red-.5f*(l.red+h.red);
        float y=m.ir-.5f*(l.ir+h.ir);
        r+=m.red; i+=m.ir;
        rr+=x*x; ii+=y*y; ri+=x*y;
    }
    float red_ac=sqrtf(rr*period)/r,ir_ac=sqrtf(ii*period)/i;
    if (red_ac<0.0005f || ir_ac<0.001f || red_ac>0.08f || ir_ac>0.08f ||
        ri<0.85f*sqrtf(rr*ii)) return 0;
    return red_ac/ir_ac;
}

static unsigned measure(unsigned bpm)
{
    unsigned period=(6000+bpm/2)/bpm;
    unsigned spacing=(period+2)/4;
    float ratios[MAX_BEATS];
    unsigned valid=0,beats=0;
    unsigned end=TOTAL-4-spacing;
    while (end>=period+spacing && beats<MAX_BEATS) {
        end-=period;
        float q=ratio(end,period,spacing);
        beats++;
        if (!q) {
            if (beats==1) return 0;
            continue;
        }
        unsigned j=valid++;
        while (j && ratios[j-1]>q) {
            ratios[j]=ratios[j-1];
            j--;
        }
        ratios[j]=q;
    }
    if (valid<2 || valid*3<beats*2) return 0;
    float q=.5f*(ratios[(valid-1)/2]+ratios[valid/2]);
    unsigned agree=0;
    for (unsigned j=0;j<valid;j++)
        agree+=fabsf(ratios[j]-q)<=.08f;
    if (agree*3<beats*2 || q<.4f || q>1.2f) return 0;
    // Illustrative R curve only. This optical assembly is not calibrated.
    float percent=(-45.060f*q+30.354f)*q+94.845f;
    return percent>=70 && percent<=100 ? (unsigned)(percent+.5f) : 0;
}

unsigned oxygen_push(uint32_t red, uint32_t ir, unsigned bpm)
{
    if (red<1000 || ir<6000 || red>=262143 || ir>=262143 ||
        (previous_red && fabsf((float)red-previous_red)>.15f*previous_red)) {
        oxygen_reset();
        return 0;
    }
    previous_red=red;
    samples[next]=(pair_t){red,ir};
    next=(next+1)%TOTAL;
    if (filled<TOTAL) filled++;
    if (bpm<35 || bpm>200 || filled<TOTAL) {
        estimate=wait=0;
        return 0;
    }
    if (wait) { wait--; return estimate; }
    wait=39;
    estimate=measure(bpm);
    return estimate;
}
