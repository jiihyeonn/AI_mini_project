#include "ap.h"

/* ------------------------------------------------------------------
 * 슬롯 주기
 *  10ms  : 입력 샘플링, 표시 갱신 (사람이 인지하는 속도)
 * 100ms  : 상태 판정, 로그        (안전 판정 주기)
 * ---------------------------------------------------------------- */
#define AP_SLOT_10MS        10u
#define AP_SLOT_100MS      100u

static void apUpdate10ms(void);
static void apUpdate100ms(void);
static void apSelfTest(void);

void apInit(void)
{
    hwInit();

    ledSetPattern(LED_PATTERN_INIT);
    buzzerSetMode(BUZZER_SHORT);

    uartPrintf(HW_UART_CH_DEBUG, "\r\n=== Leak Guard Boot ===\r\n");
    uartPrintf(HW_UART_CH_DEBUG, "relay: cut / servo: closed\r\n");
}

void apMain(void)
{
    uint32_t pre_10ms  = millis();
    uint32_t pre_100ms = pre_10ms;

    while (1) {
        uint32_t now = millis();

        /*
         * 반드시 (now - pre) >= SLOT 형태로 비교한다.
         * (now >= pre + SLOT) 로 쓰면 millis 가 오버플로하는
         * 약 49.7일 시점에 판정이 한 번 깨진다.
         * unsigned 뺄셈은 wrap 되어도 경과 시간이 정확히 나온다.
         */
        if ((now - pre_10ms) >= AP_SLOT_10MS) {
            pre_10ms += AP_SLOT_10MS;
            apUpdate10ms();
        }

        if ((now - pre_100ms) >= AP_SLOT_100MS) {
            pre_100ms += AP_SLOT_100MS;
            apUpdate100ms();
        }

        /* Day2 : 여기에 패킷 파서를 넣는다.
           uartAvailable(HW_UART_CH_LINK) 를 매 루프 확인하고
           바이트가 있으면 파서에 밀어넣는다. 슬롯에 묶지 않는 이유는
           수신 지연을 최소화해야 100ms 안에 차단할 수 있기 때문이다. */
    }
}

static void apUpdate10ms(void)
{
    buttonUpdate();
    ledUpdate();
    buzzerUpdate();
}

static void apUpdate100ms(void)
{
    static uint8_t hb_cnt = 0u;

    if (++hb_cnt >= 2u) {           /* 200ms 주기 하트비트 */
        hb_cnt = 0u;
        ledToggle(HW_LED_CH_HEARTBEAT);
    }

    /* Day2 : safetyFsmUpdate() 로 교체한다. */
    apSelfTest();
}

/* ==================================================================
 *  Day1 브링업 전용 셀프테스트
 *  온보드 파란 버튼(B1)을 누를 때마다 다음 단계로 넘어간다.
 *  통합 로직이 완성되면 apUpdate100ms 에서 호출을 지운다.
 * ================================================================== */
typedef enum {
    ST_LED_GREEN = 0,
    ST_LED_YELLOW,
    ST_LED_ORANGE,
    ST_LED_RED_BLINK,
    ST_BUZZER,
    ST_RELAY_PUMP,
    ST_RELAY_DOCK,
    ST_SERVO_SWEEP,
    ST_DONE
} selftest_step_t;

static const char *selftest_name[] = {
    "LED GREEN", "LED YELLOW", "LED ORANGE", "LED RED BLINK",
    "BUZZER",    "RELAY PUMP", "RELAY DOCK", "SERVO SWEEP", "DONE"
};

static void apSelfTest(void)
{
    static selftest_step_t step    = ST_LED_GREEN;
    static bool            entered = false;
    static uint8_t         sweep   = 0u;
    static bool            open    = false;

    if (buttonGetPressed(HW_BUTTON_CH_RESET) == true) {
        relayCutAll();                      /* 단계 전환 시 항상 안전측 */
        buzzerSetMode(BUZZER_OFF);
        servoGotoSafe();

        step    = (step >= ST_DONE) ? ST_LED_GREEN : (selftest_step_t)(step + 1);
        entered = false;
    }

    if (entered == false) {
        entered = true;
        uartPrintf(HW_UART_CH_DEBUG, "[TEST %d] %s\r\n",
                   (int)step, selftest_name[step]);

        switch (step) {
        case ST_LED_GREEN:     ledSetPattern(LED_PATTERN_NORMAL);     break;
        case ST_LED_YELLOW:    ledSetPattern(LED_PATTERN_CAUTION);    break;
        case ST_LED_ORANGE:    ledSetPattern(LED_PATTERN_LEAK);       break;
        case ST_LED_RED_BLINK: ledSetPattern(LED_PATTERN_DANGER);     break;
        case ST_BUZZER:        buzzerSetMode(BUZZER_FAST);            break;
        case ST_RELAY_PUMP:    relayEnable(HW_RELAY_CH_PUMP);         break;
        case ST_RELAY_DOCK:    relayEnable(HW_RELAY_CH_DOCK);         break;
        case ST_SERVO_SWEEP:   sweep = 0u; open = false;              break;
        case ST_DONE:
        default:               ledSetPattern(LED_PATTERN_COMM_ERR);   break;
        }
    }

    if (step == ST_SERVO_SWEEP) {
        if (++sweep >= 10u) {               /* 100ms 슬롯 x 10 = 1초 */
            sweep = 0u;
            open  = (open == true) ? false : true;
            servoSetAngle((open == true) ? HW_SERVO_ANGLE_OPEN
                                         : HW_SERVO_ANGLE_CLOSED);
        }
    }
}
