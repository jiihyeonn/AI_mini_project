#include "hw.h"

bool hwInit(void)
{
    bool ret = true;

    /*
     * 초기화 순서가 곧 안전 설계다.
     * 릴레이를 가장 먼저 안전측으로 내린 다음에 나머지를 올린다.
     * 아래에서 어떤 초기화가 실패하더라도 부하는 이미 차단 상태다.
     */
    if (relayInit()  == false) { ret = false; }
    if (ledInit()    == false) { ret = false; }
    if (buttonInit() == false) { ret = false; }
    if (servoInit()  == false) { ret = false; }
    if (buzzerInit() == false) { ret = false; }
    if (uartInit()   == false) { ret = false; }

    return ret;
}

uint32_t millis(void)
{
    return HAL_GetTick();
}
