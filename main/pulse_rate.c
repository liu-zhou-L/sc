#include "pulse_rate.h"
#include <math.h>
#include <string.h>

enum { WINDOW=125, MIN_LAG=7, MAX_LAG=43 };
static float signal_ir[WINDOW], filtered[WINDOW], corr[MAX_LAG+2];
static unsigned candidate, count, partial, sum, bpm, pos, filled, step;

void pulse_reset(void)
{
    candidate=count=partial=sum=bpm=pos=filled=step=0;
}

// Normalized autocorrelation of a five-second window at 25 Hz.
static unsigned estimate(void)
{
    float energy=0,recent=0;
    // Smooth the derivative to reduce the impact of high-frequency noise.
    for (int i=1;i<WINDOW-1;i++) {
        float x=.25f*(signal_ir[i-1]+2*signal_ir[i]+signal_ir[i+1]);
        filtered[i]=x;
        energy+=x*x;
        if (i>=WINDOW-21) recent+=x*x;
    }
    // Do not report a previous pulse after the optical signal disappears.
    if (energy<WINDOW*8*8 || recent<20*8*8 || recent<.012f*energy) return 0;
    float best=0;
    for (int lag=MIN_LAG-1;lag<=MAX_LAG+1;lag++) {
        float xy=0,xx=0,yy=0;
        for (int i=lag+1;i<WINDOW-1;i++) {
            float x=filtered[i],y=filtered[i-lag];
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
    if (count==WINDOW && step++%10==0) {
        unsigned rate=estimate();
        if (!rate) {
            candidate=bpm=0;
        } else if (bpm && fabsf((float)rate-bpm)<=.15f*bpm) {
            bpm=(2*bpm+rate+1)/3;
            candidate=0;
        } else if (candidate && fabsf((float)rate-candidate)<=.08f*candidate) {
            bpm=(rate+candidate+1)/2;
            candidate=0;
        } else {
            // Confirm acquisition and large jumps on the next analysis frame.
            candidate=rate;
            bpm=0;
        }
    }
    return bpm;
}
