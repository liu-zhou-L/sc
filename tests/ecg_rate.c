#include "ecg_rate.h"
#include <assert.h>
#include <math.h>
#include <stdlib.h>
#include <stdio.h>

static unsigned run_rate(unsigned period)
{
    ecg_rate_reset();
    unsigned result=0;
    for (unsigned i=0;i<1500;i++) {
        unsigned phase=i%period;
        float pulse=phase==0?40:phase==1?180:phase==2?500:
                    phase==3?180:phase==4?40:phase==35?100:0;
        int sample=2048+(int)(4*sinf(i*.025))+ (int)pulse;
        result=ecg_rate_push(sample);
    }
    return result;
}

int main(void)
{
    const unsigned periods[]={150,100,80,50,33};
    for (unsigned i=0;i<sizeof periods/sizeof *periods;i++) {
        unsigned expected=(6000+periods[i]/2)/periods[i];
        unsigned result=run_rate(periods[i]);
        printf("ECG %u -> %u BPM\n",expected,result);
        assert(result && abs((int)result-(int)expected)<=2);
    }

    ecg_rate_reset();
    for (unsigned i=0;i<400;i++) assert(!ecg_rate_push(2048));
    assert(!ecg_rate_push(-1));
}
