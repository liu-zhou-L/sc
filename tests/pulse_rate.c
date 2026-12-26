#include <stdlib.h>
#include "pulse_rate.h"
#include <math.h>
#include <assert.h>
#include <stdio.h>
int main(void)
{
    int rates[]={40,60,72,90,120,150,180};
    for (unsigned j=0;j<sizeof rates/sizeof *rates;j++) {
        pulse_reset();
        int result=0;
        for (int i=0;i<900;i++) {
            double t=6.283185307*rates[j]*i/6000;
            result=pulse_push(50000+450*sin(t)+90*sin(2*t)+i%17);
            if (i<500) assert(!result);
        }
        printf("%d -> %d\n",rates[j],result);
        assert(abs(result-rates[j])<=2);
        assert(!pulse_push(4300));
    }
    for (int i=0;i<900;i++) assert(!pulse_push(45000));
    assert(!pulse_push(262143));
}
