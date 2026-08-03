#include "led.h"

/* 채널 인덱스 -> 실제 핀 (Day1 셀프테스트에서 개별 제어할 때만 사용) */
static const uint16_t s_pin[HW_LED_CH_MAX] = {
    HW_LED_G_PIN,   /* HW_LED_CH_GREEN  */
    HW_LED_Y_PIN,   /* HW_LED_CH_YELLOW */
    HW_LED_R_PIN,   /* HW_LED_CH_RED    */
};

static LedPattern s_pat = LEDP_INIT;

void ledInit(void)
{
    /* 시작은 전부 소등(안전측). GPIO 모드 자체는 CubeMX MX_GPIO_Init 소관.
     * BSRR 상위 16비트 = Reset 이므로 3핀을 한 번에 끈다. */
    HW_LED_PORT->BSRR = (uint32_t)HW_LED_ALL_MASK << 16;
    s_pat = LEDP_INIT;

    HAL_GPIO_WritePin(LED_HEARTBEAT_PORT, LED_HEARTBEAT_PIN, GPIO_PIN_RESET);
}

void ledHeartbeatToggle(void)
{
    /* 상태 LED 3핀과 달리 원자성이 필요 없다. 다른 핀과 묶여 표시되는
     * 정보가 아니라 "루프가 돌고 있다" 하나뿐이기 때문이다. */
    HAL_GPIO_TogglePin(LED_HEARTBEAT_PORT, LED_HEARTBEAT_PIN);
}

void ledSetPattern(LedPattern p)
{
    s_pat = p;
}

void ledWrite(uint8_t ch, uint8_t on)
{
    if (ch >= HW_LED_CH_MAX) return;
    /* on  -> BSRR 하위16(Set) / off -> 상위16(Reset) */
    HW_LED_PORT->BSRR = on ? (uint32_t)s_pin[ch]
                           : ((uint32_t)s_pin[ch] << 16);
}

void ledUpdate(uint32_t now_ms)
{
    /* 점멸 위상: now_ms 만 있으면 되므로 상태(변수) 없이 계산 가능 */
    uint8_t fast = (now_ms % 300)  < 150;   /* ~3.3Hz 빠른 점멸 */
    uint8_t alt  = (now_ms % 800)  < 400;   /* 황↔적 교대 위상  */

    uint8_t g = 0, y = 0, r = 0;
    switch (s_pat) {
        case LEDP_NORMAL:    g = 1;                break;
        case LEDP_CAUTION:   y = 1;                break;
        case LEDP_LEAK:      y = fast;             break;
        case LEDP_DANGER:    r = fast;             break;
        case LEDP_COMM_WARN: y = alt;  r = !alt;   break;
        case LEDP_COMM_TRIP: r = fast;             break;
        case LEDP_INIT:      g = fast; y = fast; r = fast; break;
        default: break;
    }

    /* 3핀을 BSRR 단일 write 로 "원자적" 갱신.
     * 왜 원자적이어야 하나: GPIO 를 3번 나눠 쓰면 그 사이 인터럽트가 끼어들어
     * "황+적 동시 점등" 같은 순간적 모순 표시가 생길 수 있다. */
    uint32_t set = 0, clr = 0;
    if (g) set |= HW_LED_G_PIN; else clr |= HW_LED_G_PIN;
    if (y) set |= HW_LED_Y_PIN; else clr |= HW_LED_Y_PIN;
    if (r) set |= HW_LED_R_PIN; else clr |= HW_LED_R_PIN;

    HW_LED_PORT->BSRR = set | (clr << 16);
}
