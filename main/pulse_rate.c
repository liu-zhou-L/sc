#include "pulse_rate.h"
#include <math.h>
#include <string.h>

enum { WINDOW=125, MIN_LAG=7, MAX_LAG=43 };
static float signal_ir[WINDOW], corr[MAX_LAG+2];
static unsigned count, partial, sum, bpm, pos, filled, step;

void pulse_reset(void)
{
    count=partial=sum=bpm=pos=filled=step=0;
}

// Normalized autocorrelation of a five-second window at 25 Hz.
static unsigned estimate(void)
{
    float energy=0;
    for (int i=0;i<WINDOW;i++) energy+=signal_ir[i]*signal_ir[i];
    if (energy<WINDOW*8*8) return 0;
    float best=0;
    for (int lag=MIN_LAG-1;lag<=MAX_LAG+1;lag++) {
        float xy=0,xx=0,yy=0;
        for (int i=lag;i<WINDOW;i++) {
            float x=signal_ir[i],y=signal_ir[i-lag];
            xy+=x*y;
            xx+=x*x;
            yy+=y*y;
        }
        corr[lag]=xy/sqrtf(xx*yy+1);
        if (lag>=MIN_LAG && lag<=MAX_LAG && corr[lag]>best) best=corr[lag];
    }
    // Prefer the first strong peak over a multiple of the beat period.
    for (int k=MIN_LAG;k<=MAX_LAG;k++) {
        float a=corr[k-1],b=corr[k],c=corr[k+1];
        if (b<0.65f || b<best*0.90f || b<=a || b<c) continue;
        float period=k+0.5f*(a-c)/(a-2*b+c);
        unsigned rate=(unsigned)(1500.0f/period+0.5f);
        if (rate>=35 && rate<=200) return rate;
    }
    return 0;
}

unsigned pulse_push(uint32_t ir)
{
    static float prev[3];
    if (ir<6000 || ir>=262143) {
        pulse_reset();
        return 0;
    }
    sum+=ir;
    if (++partial<4) return bpm;
    float mean=sum*0.25f;
    partial=sum=0;
    // A short difference suppresses DC and slow baseline drift.
    float change=mean-prev[pos];
    prev[pos]=mean;
    pos=(pos+1)%3;
    if (filled<3) {
        filled++;
        return 0;
    }
    if (fabsf(change)>mean*0.15f) {
        pulse_reset();
        return 0;
    }
    if (count==WINDOW) {
        memmove(signal_ir,signal_ir+1,(WINDOW-1)*sizeof(float));
        count--;
    }
    signal_ir[count++]=change;
    if (count==WINDOW && step++%10==0) bpm=estimate();
    return bpm;
}
