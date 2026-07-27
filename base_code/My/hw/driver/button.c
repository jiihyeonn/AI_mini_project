#include "button.h"

typedef struct {
    GPIO_TypeDef *p_port;
    uint16_t      pin;
    GPIO_PinState on_state;     /* 눌렸을 때의 핀 레벨 */
} button_tbl_t;

static const button_tbl_t button_tbl[HW_BUTTON_MAX_CH] = {
    { BUTTON_RESET_PORT, BUTTON_RESET_PIN, BUTTON_RESET_ON_STATE },
};

static bool    btn_stable[HW_BUTTON_MAX_CH];
static bool    btn_candidate[HW_BUTTON_MAX_CH];
static uint8_t btn_count[HW_BUTTON_MAX_CH];
static bool    btn_press_evt[HW_BUTTON_MAX_CH];

bool buttonInit(void)
{
    uint8_t ch;

    for (ch = 0; ch < HW_BUTTON_MAX_CH; ch++) {
        btn_stable[ch]    = false;
        btn_candidate[ch] = false;
        btn_count[ch]     = 0u;
        btn_press_evt[ch] = false;
    }
    return true;
}

/*
 * EXTI 를 쓰지 않는 이유 :
 * 기계식 접점은 한 번 누를 때 수십 번의 채터링을 만든다.
 * EXTI 로 받으면 그 채터링이 그대로 인터럽트 폭주가 되어
 * 메인 루프의 실시간성을 깎아먹는다. 10ms 주기 샘플링이
 * 안전 시스템에서는 훨씬 예측 가능하다.
 */
void buttonUpdate(void)
{
    uint8_t ch;

    for (ch = 0; ch < HW_BUTTON_MAX_CH; ch++) {
        bool raw = (HAL_GPIO_ReadPin(button_tbl[ch].p_port, button_tbl[ch].pin)
                    == button_tbl[ch].on_state) ? true : false;

        if (raw != btn_candidate[ch]) {
            btn_candidate[ch] = raw;        /* 새 후보값, 카운트 리셋 */
            btn_count[ch]     = 0u;
            continue;
        }
        if (raw == btn_stable[ch]) {
            btn_count[ch] = 0u;             /* 이미 확정된 값 */
            continue;
        }
        if (++btn_count[ch] < HW_BUTTON_DEBOUNCE_CNT) {
            continue;                       /* 아직 안정화 전 */
        }

        btn_count[ch]  = 0u;
        btn_stable[ch] = raw;

        if (btn_stable[ch] == true) {       /* 안 눌림 -> 눌림 에지 */
            btn_press_evt[ch] = true;
        }
    }
}

bool buttonGetPressed(uint8_t ch)
{
    bool evt;

    if (ch >= HW_BUTTON_MAX_CH) { return false; }

    evt               = btn_press_evt[ch];
    btn_press_evt[ch] = false;
    return evt;
}

bool buttonIsHeld(uint8_t ch)
{
    return (ch < HW_BUTTON_MAX_CH) ? btn_stable[ch] : false;
}
