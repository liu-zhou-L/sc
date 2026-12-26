#include "oxygen.h"
#include "pulse_rate.h"
#include <assert.h>
#include <math.h>
#include <stdio.h>

int main(void)
{
    for (int k=0;k<4;k++) {
        oxygen_reset();
        pulse_reset();
        unsigned oxygen=0,hr=0;
        for (int j=0;j<900;j++) {
            float v=sinf(j*6.2831853f*1.2f/100);
            unsigned ir=50000+1000*v;
            unsigned red=40000+800*v*(k==0?0.6f:k==1?0.9f:k==2?-0.6f:0);
            hr=pulse_push(ir);
            oxygen=oxygen_push(red,ir,hr);
            if (j<500) assert(!oxygen);
        }
        printf("%u BPM, SpO2 %u\n",hr,oxygen);
        assert(hr==72 && oxygen==(k==0?97:k==1?86:0));
        assert(!oxygen_push(40000,4000,hr));
        assert(!oxygen_push(262143,50000,hr));
    }
}
