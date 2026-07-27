#include "relay.h"

typedef struct {
    GPIO_TypeDef *p_port;
    uint16_t      pin;
} relay_tbl_t;

static const relay_tbl_t relay_tbl[HW_RELAY_MAX_CH] = {
    { RELAY_PORT, RELAY_PUMP_PIN },
    { RELAY_PORT, RELAY_DOCK_PIN },
};

static bool relay_enabled[HW_RELAY_MAX_CH];

static void relayDrive(uint8_t ch, bool energize)
{
    GPIO_PinState state;

#if (HW_RELAY_ACTIVE_LOW == 1)
    state = (energize == true) ? GPIO_PIN_RESET : GPIO_PIN_SET;
#else
    state = (energize == true) ? GPIO_PIN_SET   : GPIO_PIN_RESET;
#endif

    HAL_GPIO_WritePin(relay_tbl[ch].p_port, relay_tbl[ch].pin, state);
    relay_enabled[ch] = energize;
}

bool relayInit(void)
{
    uint8_t ch;

    /* 자가진단이 끝나기 전까지는 무조건 차단 상태를 유지한다 */
    for (ch = 0; ch < HW_RELAY_MAX_CH; ch++) {
        relayDrive(ch, false);
    }
    return true;
}

void relayEnable(uint8_t ch)
{
    if (ch >= HW_RELAY_MAX_CH) { return; }
    relayDrive(ch, true);
}

void relayCut(uint8_t ch)
{
    if (ch >= HW_RELAY_MAX_CH) { return; }
    relayDrive(ch, false);
}

void relayCutAll(void)
{
    uint8_t ch;

    /*
     * 두 채널이 같은 포트에 있으므로 BSRR 한 번으로 동시에 떨어뜨린다.
     * Fail-safe 경로에서 두 릴레이가 시간차를 두고 차단되면
     * 그 사이에 도크 전원만 살아있는 위험 구간이 생긴다.
     */
#if (HW_RELAY_ACTIVE_LOW == 1)
    RELAY_PORT->BSRR = (uint32_t)RELAY_ALL_MSK;
#else
    RELAY_PORT->BSRR = ((uint32_t)RELAY_ALL_MSK) << 16u;
#endif

    for (ch = 0; ch < HW_RELAY_MAX_CH; ch++) {
        relay_enabled[ch] = false;
    }
}

bool relayIsEnabled(uint8_t ch)
{
    return (ch < HW_RELAY_MAX_CH) ? relay_enabled[ch] : false;
}
