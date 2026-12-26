#include <assert.h>
#include "smoke_alarm.h"

int main(void)
{
    smoke_alarm_t a={0};
    assert(SMOKE_DEFAULT_LIMIT==30);
    assert(!smoke_alarm_update(&a,30,true,30));
    assert(!smoke_alarm_update(&a,30,true,80));
    assert(!smoke_alarm_update(&a,30,false,100));
    for (int i=1;i<=3;i++) assert(smoke_alarm_update(&a,30,true,30)==(i==3));
    for (int i=0;i<10;i++) assert(smoke_alarm_update(&a,30,true,26));
    for (int i=0;i<4;i++) assert(smoke_alarm_update(&a,30,true,25));
    assert(smoke_alarm_update(&a,30,false,0));
    for (int i=1;i<=5;i++) assert(smoke_alarm_update(&a,30,true,25)==(i<5));
    for (int i=1;i<=3;i++) assert(smoke_alarm_update(&a,1,true,1)==(i==3));
    for (int i=1;i<=5;i++) assert(smoke_alarm_update(&a,1,true,0)==(i<5));
    for (int i=1;i<=3;i++) assert(smoke_alarm_update(&a,100,true,100)==(i==3));
    assert(!smoke_alarm_update(&a,0,true,100));
}
