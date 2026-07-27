#include "led.h"

typedef struct {
    GPIO_TypeDef *p_port;
    uint16_t      pin;
} led_tbl_t;

static const led_tbl_t led_tbl[HW_LED_MAX_CH] = {
    { LED_STATUS_PORT,    LED_GREEN_PIN     },
    { LED_STATUS_PORT,    LED_YELLOW_PIN    },
    { LED_STATUS_PORT,    LED_ORANGE_PIN    },
    { LED_STATUS_PORT,    LED_RED_PIN       },
    { LED_HEARTBEAT_PORT, LED_HEARTBEAT_PIN },
};

/* 아래 상태 변수는 ap 계층(메인 루프)에서만 접근한다.
   ISR 과 공유하게 되는 순간 volatile 을 붙여야 한다. */
static led_pattern_t led_pattern    = LED_PATTERN_OFF;
static uint16_t      led_steady_msk = 0;
static uint16_t      led_blink_msk  = 0;
static uint16_t      led_alt_msk    = 0;
static uint16_t      led_tick       = 0;
static uint8_t       led_phase      = 0;

/*
 * BSRR : 하위 16bit 에 1 -> Set, 상위 16bit 에 1 -> Reset.
 * 두 동작이 한 번의 write 사이클에 끝나므로 상태 LED 4개가
 * 어긋난 중간 상태로 보이는 구간이 존재하지 않는다.
 * (ledOn/ledOff 를 4번 부르는 것과의 결정적 차이)
 */
static void ledStatusWrite(uint16_t on_msk)
{
    LED_STATUS_PORT->BSRR =
          (uint32_t)on_msk
        | ((uint32_t)((uint16_t)(LED_STATUS_ALL_MSK & (uint16_t)~on_msk)) << 16u);
}

bool ledInit(void)
{
    led_pattern    = LED_PATTERN_OFF;
    led_steady_msk = 0u;
    led_blink_msk  = 0u;
    led_alt_msk    = 0u;
    led_tick       = 0u;
    led_phase      = 0u;

    ledStatusWrite(0u);
    ledOff(HW_LED_CH_HEARTBEAT);

    return true;
}

void ledOn(uint8_t ch)
{
    if (ch >= HW_LED_MAX_CH) { return; }
    HAL_GPIO_WritePin(led_tbl[ch].p_port, led_tbl[ch].pin, GPIO_PIN_SET);
}

void ledOff(uint8_t ch)
{
    if (ch >= HW_LED_MAX_CH) { return; }
    HAL_GPIO_WritePin(led_tbl[ch].p_port, led_tbl[ch].pin, GPIO_PIN_RESET);
}

void ledToggle(uint8_t ch)
{
    if (ch >= HW_LED_MAX_CH) { return; }
    HAL_GPIO_TogglePin(led_tbl[ch].p_port, led_tbl[ch].pin);
}

void ledSetPattern(led_pattern_t pattern)
{
    if (pattern == led_pattern) {
        return;                 /* 같은 상태면 점멸 위상을 깨지 않는다 */
    }
    led_pattern = pattern;
    led_tick    = 0u;
    led_phase   = 1u;
    led_alt_msk = 0u;

    switch (pattern) {
    case LED_PATTERN_NORMAL:
        led_steady_msk = LED_GREEN_PIN;   led_blink_msk = 0u;               break;
    case LED_PATTERN_CAUTION:
        led_steady_msk = LED_YELLOW_PIN;  led_blink_msk = 0u;               break;
    case LED_PATTERN_LEAK:
        led_steady_msk = LED_ORANGE_PIN;  led_blink_msk = 0u;               break;
    case LED_PATTERN_DANGER:
        led_steady_msk = 0u;              led_blink_msk = LED_RED_PIN;      break;
    case LED_PATTERN_COMM_ERR:
        led_steady_msk = 0u;              led_blink_msk = LED_YELLOW_PIN;
        led_alt_msk    = LED_RED_PIN;                                       break;
    case LED_PATTERN_INIT:
        led_steady_msk = 0u;              led_blink_msk = LED_STATUS_ALL_MSK; break;
    case LED_PATTERN_OFF:
    default:
        led_steady_msk = 0u;              led_blink_msk = 0u;               break;
    }

    ledStatusWrite((uint16_t)(led_steady_msk | led_blink_msk));
}

led_pattern_t ledGetPattern(void)
{
    return led_pattern;
}

void ledUpdate(void)
{
    if ((led_blink_msk == 0u) && (led_alt_msk == 0u)) {
        return;
    }
    if (++led_tick < (HW_LED_BLINK_PERIOD_MS / 10u)) {
        return;
    }
    led_tick   = 0u;
    led_phase ^= 1u;

    if (led_phase != 0u) {
        ledStatusWrite((uint16_t)(led_steady_msk | led_blink_msk));
    } else {
        ledStatusWrite((uint16_t)(led_steady_msk | led_alt_msk));
    }
}
