#include "ap.h"
#include "packet.h"
#include "safety_fsm.h"

/* ------------------------------------------------------------------
 * 슬롯 주기
 *  10ms  : 입력 샘플링, 표시 갱신 (사람이 인지하는 속도)
 * 100ms  : 상태 판정, 텔레메트리   (안전 판정 주기)
 * ---------------------------------------------------------------- */
#define AP_SLOT_10MS        10u
#define AP_SLOT_100MS      100u
#define AP_HB_SLOT_CNT       2u     /* 100ms x 2 = 200ms 하트비트 */

/*
 * Day1 브링업 셀프테스트 스위치.
 * 1 로 두면 safetyFsmUpdate() 대신 apSelfTest() 가 돌아간다.
 * 둘을 동시에 켤 수 없는 이유 : 리셋 버튼(B1)을 서로 소비한다.
 * (buttonGetPressed 는 읽으면 플래그가 지워지는 1회 소비형)
 */
#define AP_USE_SELFTEST      0

static void apUpdate10ms(uint32_t now);
static void apUpdate100ms(void);

#if (AP_USE_SELFTEST == 1)
static void apSelfTest(void);
#endif

void apInit(void)
{
    hwInit();

    uartPrintf(HW_UART_CH_DEBUG, "\r\n=== Leak Guard Boot ===\r\n");
    uartPrintf(HW_UART_CH_DEBUG, "relay: cut / servo: closed\r\n");

#if (AP_USE_SELFTEST == 1)
    packetInit();
    ledSetPattern(LEDP_INIT);
#else
    /* FSM 을 INIT 상태로 진입시킨다. 진입 동작이 곧 전부 차단이다.
       (packetInit 은 safetyFsmInit 안에서 함께 처리된다) */
    safetyFsmInit();
#endif

    buzzerSetMode(BUZZER_SHORT);        /* 부팅 완료 알림 1회 */
}

void apMain(void)
{
    uint32_t pre_10ms  = millis();
    uint32_t pre_100ms = pre_10ms;

    while (1) {
        uint32_t now = millis();

        /*
         * 패킷 파서는 슬롯에 묶지 않고 매 루프 돌린다.
         * 100ms 슬롯에 넣으면 수신 시각 인식이 최대 100ms 늦어지고,
         * 그만큼 차단이 늦는다. 파서 자체는 링버퍼를 비우는 것뿐이라 싸다.
         */
        (void)packetUpdate();

        /*
         * 반드시 (now - pre) >= SLOT 형태로 비교한다.
         * (now >= pre + SLOT) 로 쓰면 millis 가 오버플로하는
         * 약 49.7일 시점에 판정이 한 번 깨진다.
         * unsigned 뺄셈은 wrap 되어도 경과 시간이 정확히 나온다.
         */
        if ((now - pre_10ms) >= AP_SLOT_10MS) {
            pre_10ms += AP_SLOT_10MS;
            apUpdate10ms(now);
        }

        if ((now - pre_100ms) >= AP_SLOT_100MS) {
            pre_100ms += AP_SLOT_100MS;
            apUpdate100ms();
        }
    }
}

static void apUpdate10ms(uint32_t now)
{
    buttonUpdate();

    /* 점멸 위상을 now_ms 로만 계산하므로 드라이버가 내부 상태를 갖지 않는다.
       FSM 은 상태 진입 시 ledSetPattern() 을 1회 부를 뿐이고,
       실제 깜빡임 타이밍은 여기서 만들어진다. */
    ledUpdate(now);
    buzzerUpdate();

    /* 와이퍼 스윙도 같은 원칙이다 — FSM 은 servoSetMode() 를 1회 부를 뿐,
       각도를 한 스텝씩 밀어내는 것은 여기서 한다. 100ms 슬롯에 두면
       스텝이 성기어져 와이퍼가 뚝뚝 끊기며 움직인다. */
    servoUpdate(now);
}

static void apUpdate100ms(void)
{
    static uint8_t hb_cnt = 0u;

    if (++hb_cnt >= AP_HB_SLOT_CNT) {
        hb_cnt = 0u;
        ledHeartbeatToggle();           /* 온보드 LD2 (PA5) */
    }

#if (AP_USE_SELFTEST == 1)
    apSelfTest();
#else
    /* 판정 -> 출력 -> 텔레메트리 송신까지 여기서 끝난다. */
    safetyFsmUpdate();
#endif
}

#if (AP_USE_SELFTEST == 1)
/* ==================================================================
 *  Day1 브링업 전용 셀프테스트
 *  온보드 파란 버튼(B1)을 누를 때마다 다음 단계로 넘어간다.
 * ================================================================== */
typedef enum {
    ST_LED_GREEN = 0,
    ST_LED_YELLOW,
    ST_LED_YELLOW_BLINK,
    ST_LED_RED_BLINK,
    ST_BUZZER,
    ST_RELAY_PUMP,
    ST_RELAY_DOCK,
    ST_SERVO_WIPE,
    ST_DONE
} selftest_step_t;

static const char *selftest_name[] = {
    "LED GREEN", "LED YELLOW", "LED YELLOW BLINK", "LED RED BLINK",
    "BUZZER",    "RELAY PUMP", "RELAY DOCK",       "SERVO WIPE", "DONE"
};

static void apSelfTest(void)
{
    static selftest_step_t step    = ST_LED_GREEN;
    static bool            entered = false;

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
        case ST_LED_GREEN:        ledSetPattern(LEDP_NORMAL);    break;
        case ST_LED_YELLOW:       ledSetPattern(LEDP_CAUTION);   break;
        case ST_LED_YELLOW_BLINK: ledSetPattern(LEDP_LEAK);      break;
        case ST_LED_RED_BLINK:    ledSetPattern(LEDP_DANGER);    break;
        case ST_BUZZER:           buzzerSetMode(BUZZER_FAST);    break;
        case ST_RELAY_PUMP:       relayEnable(HW_RELAY_CH_PUMP); break;
        case ST_RELAY_DOCK:       relayEnable(HW_RELAY_CH_DOCK); break;
        /* 실제 LEAK 에서 도는 것과 같은 궤적으로 왕복시킨다. 휴지를 물린
           채로 기구부 끝에 부딪히지 않는지 여기서 확인한다.
           HW_SERVO_WIPE_MAX_CYCLES 왕복 후에는 스스로 PARK 로 멈춘다. */
        case ST_SERVO_WIPE:       servoSetMode(SERVO_MODE_WIPE); break;
        case ST_DONE:
        default:                  ledSetPattern(LEDP_COMM_WARN); break;
        }
    }
}
#endif /* AP_USE_SELFTEST */
