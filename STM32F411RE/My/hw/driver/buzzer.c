#include "buzzer.h"

static buzzer_mode_t buzzer_mode     = BUZZER_OFF;
static uint16_t      buzzer_tick     = 0;
static uint16_t      buzzer_on_tick  = 0;   /* 10ms 단위 */
static uint16_t      buzzer_period   = 0;   /* 10ms 단위, 0 이면 패턴 없음 */
static bool          buzzer_oneshot  = false;

static void buzzerOut(bool on)
{
    uint32_t ccr = 0u;

    if (on == true) {
        ccr = (HW_BUZZER_TIM.Init.Period + 1u) / 2u;    /* 듀티 50% */
    }
    __HAL_TIM_SET_COMPARE(&HW_BUZZER_TIM, HW_BUZZER_CH, ccr);
}

bool buzzerInit(void)
{
    buzzerOut(false);

    if (HAL_TIM_PWM_Start(&HW_BUZZER_TIM, HW_BUZZER_CH) != HAL_OK) {
        return false;
    }
    buzzer_mode = BUZZER_OFF;
    return true;
}

void buzzerSetMode(buzzer_mode_t mode)
{
    if (mode == buzzer_mode) { return; }

    buzzer_mode    = mode;
    buzzer_tick    = 0u;
    buzzer_oneshot = false;

    switch (mode) {
    case BUZZER_SHORT: buzzer_period = 0u;   buzzer_on_tick = 10u;
                       buzzer_oneshot = true;                       break;
    case BUZZER_SLOW:  buzzer_period = 100u; buzzer_on_tick = 20u;  break;
    case BUZZER_FAST:  buzzer_period = 20u;  buzzer_on_tick = 10u;  break;
    case BUZZER_CONT:  buzzer_period = 0u;   buzzer_on_tick = 0u;   break;
    case BUZZER_OFF:
    default:           buzzer_period = 0u;   buzzer_on_tick = 0u;   break;
    }

    buzzerOut((mode == BUZZER_OFF) ? false : true);
}

void buzzerUpdate(void)
{
    if ((buzzer_mode == BUZZER_OFF) || (buzzer_mode == BUZZER_CONT)) {
        return;
    }

    buzzer_tick++;

    if (buzzer_oneshot == true) {
        if (buzzer_tick >= buzzer_on_tick) {
            buzzerSetMode(BUZZER_OFF);
        }
        return;
    }

    if (buzzer_tick >= buzzer_period) {
        buzzer_tick = 0u;
        buzzerOut(true);
    } else if (buzzer_tick == buzzer_on_tick) {
        buzzerOut(false);
    } else {
        /* 유지 */
    }
}
