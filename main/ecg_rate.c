#include "ecg_rate.h"
#include <math.h>
#include <string.h>

enum { MIN_RR=30, MAX_RR=171, REFRACTORY=25, STALE=250 };
static float baseline, previous[2], magnitude[2], noise, qrs;
static unsigned samples, last_peak, candidate_rr, bpm;
static int initialized, have_peak;

void ecg_rate_reset(void)
{
    baseline=0;
    memset(previous,0,sizeof previous);
    memset(magnitude,0,sizeof magnitude);
    noise=qrs=0;
    samples=last_peak=candidate_rr=bpm=0;
    initialized=have_peak=0;
}

static unsigned rate_for_rr(unsigned rr)
{
    return (6000+rr/2)/rr;
}

static void accept_peak(unsigned at,float amplitude)
{
    if (amplitude>qrs) qrs=.75f*qrs+.25f*amplitude;
    if (!have_peak) {
        last_peak=at;
        have_peak=1;
        return;
    }

    unsigned rr=at-last_peak;
    if (rr<MIN_RR) return;
    last_peak=at;
    if (rr>MAX_RR) {
        bpm=candidate_rr=0;
        return;
    }

    if (!bpm) {
        if (candidate_rr && fabsf((float)rr-candidate_rr)<=.15f*candidate_rr) {
            candidate_rr=(candidate_rr+rr+1)/2;
            bpm=rate_for_rr(candidate_rr);
        } else {
            candidate_rr=rr;
        }
        return;
    }

    unsigned current_rr=rate_for_rr(bpm);
    if (fabsf((float)rr-current_rr)<=.20f*current_rr) {
        bpm=(2*bpm+rate_for_rr(rr)+1)/3;
        candidate_rr=0;
    } else if (candidate_rr &&
               fabsf((float)rr-candidate_rr)<=.10f*candidate_rr) {
        candidate_rr=(candidate_rr+rr+1)/2;
        bpm=rate_for_rr(candidate_rr);
        candidate_rr=0;
    } else {
        candidate_rr=rr;
        bpm=0;
    }
}

unsigned ecg_rate_push(int sample)
{
    if (sample<0 || sample>4095) {
        ecg_rate_reset();
        return 0;
    }
    if (!initialized) {
        baseline=(float)sample;
        initialized=1;
    }
    baseline+=.01f*((float)sample-baseline);
    float filtered=(float)sample-baseline;
    filtered=(filtered+previous[0]+previous[1])/3;
    previous[1]=previous[0];
    previous[0]=(float)sample-baseline;
    float level=fabsf(filtered);
    noise+=.005f*(level-noise);
    float threshold=fmaxf(25.0f,fmaxf(3.0f*noise,.40f*qrs));

    if (magnitude[0]>magnitude[1] && magnitude[0]>=level &&
        magnitude[0]>=threshold) {
        unsigned peak_at=samples ? samples-1 : 0;
        if (!have_peak || peak_at-last_peak>=REFRACTORY)
            accept_peak(peak_at,magnitude[0]);
    }
    magnitude[1]=magnitude[0];
    magnitude[0]=level;
    samples++;

    if (have_peak && samples-last_peak>STALE) {
        have_peak=0;
        candidate_rr=bpm=0;
        qrs=0;
    }
    return bpm;
}
