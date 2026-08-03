#include "safety_fsm.h"
#include "packet.h"

/* 비전 판정 단계. FSM 상태와 분리해 둔 이유 : 통신 상태(WARN/TRIP)가
   비전 판정을 덮어쓰기 때문에, 두 축을 섞으면 히스테리시스가 꼬인다.

   Jetson analyzer 의 LEVELS 와 1:1 로 대응한다.
       NORMAL -> LV_NORMAL / SMALL_LEAK -> LV_CAUTION
       WARNING -> LV_LEAK  / DANGER     -> LV_DANGER */
typedef enum {
    LV_NORMAL = 0,
    LV_CAUTION,
    LV_LEAK,
    LV_DANGER
} vision_level_t;

static const char *s_name[FSM_MAX] = {
    "INIT", "NORMAL", "CAUTION", "LEAK", "DANGER", "COMM_WARN", "COMM_TRIP"
};

static fsm_state_t     s_state;
static bool            s_latched;

static vision_level_t  s_level;         /* 확정된 비전 단계 */
static vision_level_t  s_cand;          /* 후보 단계        */
static uint8_t         s_cand_cnt;      /* 후보 연속 프레임 */
static uint32_t        s_serr_cnt;      /* 센서오류 연속 프레임 */
static uint32_t        s_danger_cnt;    /* DANGER 연속 프레임 (래치 확정용) */
static uint32_t        s_leak_cnt;      /* LEAK 연속 프레임 (와이퍼 확정용) */
static bool            s_wiped;         /* 이번 LEAK 구간에서 이미 닦았는가 */
static bool            s_comm_ok;

static vision_level_t fsmEvalVision(const packet_cmd_t *p);
static vision_level_t fsmLevelFromState(uint8_t state);
static vision_level_t fsmLevelFromArea(int16_t area, int16_t spread);
static vision_level_t fsmDebounce(vision_level_t target);
static void           fsmEnter(fsm_state_t next);
static bool           fsmResetAllowed(uint32_t age, const packet_cmd_t *p);

void safetyFsmInit(void)
{
    packetInit();

    s_state    = FSM_MAX;       /* fsmEnter 가 반드시 진입 동작을 하도록 */
    s_latched  = false;
    s_level    = LV_NORMAL;
    s_cand       = LV_NORMAL;
    s_cand_cnt   = 0u;
    s_serr_cnt   = 0u;
    s_danger_cnt = 0u;
    s_leak_cnt   = 0u;
    s_wiped      = false;
    s_comm_ok    = false;

    fsmEnter(FSM_INIT);
}

/* ==================================================================
 *  100ms 슬롯 본체
 * ================================================================== */
void safetyFsmUpdate(void)
{
    const packet_cmd_t *p         = packetGetLast();
    uint32_t            now       = millis();
    bool                have      = (packetGetRxCount() > 0u);
    bool                reset_req = buttonGetPressed(HW_BUTTON_CH_RESET);
    bool                latch_log = false;
    bool                wipe_req  = false;
    fsm_state_t         next;
    uint32_t            age;
    uint8_t             flags;

    /* (now - prev) 형태로만 뺀다. millis 오버플로(약 49.7일) 구간에서도
       unsigned 뺄셈은 경과 시간이 정확히 나온다. */
    age = now - packetGetLastRxTime();

    if (have == false) {
        /*
         * 부팅 후 첫 유효 패킷 이전.
         * 여기서 COMM_TRIP 으로 래치하지 않는 이유 : INIT 자체가 이미
         * 전부 차단된 안전 상태이고, Pi 를 늦게 켰다는 이유로 버튼을
         * 눌러야만 풀리는 래치를 걸면 브링업이 매번 막힌다.
         */
        s_comm_ok = false;
        next      = FSM_INIT;

    } else {
        s_comm_ok = (age < FSM_COMM_WARN_MS);

        /* --- 래치 해제 요청 --- */
        if ((reset_req == true) && (s_latched == true)) {
            if (fsmResetAllowed(age, p) == true) {
                s_latched    = false;
                s_level      = LV_NORMAL;
                s_cand       = LV_NORMAL;
                s_cand_cnt   = 0u;
                s_serr_cnt   = 0u;
                s_danger_cnt = 0u;   /* 안 지우면 해제 직후 1프레임 만에 재래치 */
                uartPrintf(HW_UART_CH_DEBUG, "[FSM] latch cleared\r\n");
            } else {
                /* 원인이 살아있는 상태에서 풀어주면 안전 장치가 아니다. */
                uartPrintf(HW_UART_CH_DEBUG,
                           "[FSM] reset rejected (area=%d zone=%d age=%lu)\r\n",
                           (int)p->area, (int)p->zone, (unsigned long)age);
            }
        }

        /* --- 우선순위 : 통신두절 > 래치유지 > 통신경고 > 비전판정 --- */
        if (age >= FSM_COMM_TRIP_MS) {
            next = FSM_COMM_TRIP;

        } else if (s_latched == true) {
            next = s_state;                 /* 래치 상태 그대로 유지 */

        } else if (age >= FSM_COMM_WARN_MS) {
            next = FSM_COMM_WARN;

        } else {
            switch (fsmDebounce(fsmEvalVision(p))) {
            case LV_DANGER:  next = FSM_DANGER;  break;
            case LV_LEAK:    next = FSM_LEAK;    break;
            case LV_CAUTION: next = FSM_CAUTION; break;
            default:         next = FSM_NORMAL;  break;
            }
        }
    }

    /*
     * --- DANGER 지속 확인 -> 래치 ---
     * 차단은 fsmEnter() 가 이미 즉시 했다. 여기서 정하는 것은 "사람이 B1 을
     * 눌러야만 풀리는 상태로 굳힐 것인가" 뿐이다. 근거는 safety_fsm.h 의
     * FSM_LATCH_CONFIRM 주석에 있다.
     *
     * fsmEnter() 앞에 두는 이유 : 래치가 걸리는 프레임에서 s_latched 가 먼저
     * true 가 되어야, 아래 safetyFsmGetFlags() 로 나가는 텔레메트리의 latched
     * 비트가 같은 프레임에 1 로 올라간다. 한 프레임 밀리면 Pi 로그에서
     * "DANGER 인데 latched=0" 이 한 번 찍혀 원인을 찾을 때 헷갈린다.
     *
     * COMM_TRIP 은 여기서 세지 않는다 — 이미 1.5s 두절을 확인한 상태라
     * fsmEnter() 안에서 즉시 래치한다.
     */
    if (next == FSM_DANGER) {
        if (s_danger_cnt < FSM_LATCH_CONFIRM) { s_danger_cnt++; }

        if ((s_danger_cnt >= FSM_LATCH_CONFIRM) && (s_latched == false)) {
            s_latched  = true;
            latch_log  = true;              /* 로그는 fsmEnter 뒤에서 */
        }
    } else {
        s_danger_cnt = 0u;
    }

    /*
     * --- LEAK 지속 확인 -> 와이퍼 1회 ---
     * 펌프 차단은 fsmEnter() 가 LEAK 진입 즉시 했다. 여기서 정하는 것은
     * "닦을 것인가" 뿐이라 늦춰도 안전 여유가 줄지 않는다.
     *
     * 연속을 요구하므로 LEAK <-> CAUTION 을 오가며 깜빡이는 동안에는 기동하지
     * 않는다. s_wiped 때문에 LEAK 이 몇 분 이어져도 닦는 것은 한 번뿐이다.
     *
     * 카운터를 지우는 것은 **완화됐을 때(NORMAL/CAUTION)뿐**이다. 그때만
     * 다음 LEAK 이 "새로 생긴 누출" 이기 때문이다.
     *
     * DANGER / COMM_WARN / COMM_TRIP 은 지우지 않고 그대로 얼려 둔다 :
     * 손이 스쳐 DANGER 로 한 프레임 튀었다 LEAK 으로 되돌아오는 것은 새 누출이
     * 아니라 같은 누출이므로, 지우면 이미 닦은 자리를 되돌아올 때마다 다시
     * 닦는다. 통신 경고/두절도 마찬가지로 "못 보고 있었을 뿐" 이라 회복만으로
     * 새 사건이 되지는 않는다. 근거는 safety_fsm.h 의 FSM_WIPE_CONFIRM 주석.
     */
    if (next == FSM_LEAK) {
        if (s_leak_cnt < FSM_WIPE_CONFIRM) { s_leak_cnt++; }

        if ((s_leak_cnt >= FSM_WIPE_CONFIRM) && (s_wiped == false)) {
            s_wiped  = true;
            wipe_req = true;                /* 기동은 fsmEnter 뒤에서 */
        }
    } else if ((next == FSM_NORMAL) || (next == FSM_CAUTION)) {
        s_leak_cnt = 0u;
        s_wiped    = false;
    } else {
        /* 유지 (동결) — 위로 튀었다 돌아오는 것은 새 사건이 아니다 */
    }

    fsmEnter(next);

    /* 와이퍼 기동. fsmEnter() 뒤에 두는 이유 : 다른 상태로 전이하는 프레임이면
       fsmEnter() 안의 servoGotoSafe() 가 방금 켠 모드를 도로 꺼야 하는데,
       순서가 반대면 LEAK 을 벗어나는 프레임에 와이퍼가 한 번 움찔한다.
       (이 프레임은 next == FSM_LEAK 이라 실제로는 전이가 없지만, 순서를
        규칙으로 고정해 두면 나중에 조건이 바뀌어도 깨지지 않는다.) */
    if (wipe_req == true) {
        servoSetMode(SERVO_MODE_WIPE);
        uartPrintf(HW_UART_CH_DEBUG,
                   "[FSM] LEAK held %u frames -> wipe x%u\r\n",
                   (unsigned int)FSM_WIPE_CONFIRM,
                   (unsigned int)HW_SERVO_WIPE_MAX_CYCLES);
    }

    /* 래치 로그는 여기서. uartPrintf 는 blocking 이므로 출력 처리보다 앞에
       두지 않는다. 이 시점에 relayCutAll 은 이미 5초 전 DANGER 진입 때
       끝났으므로 차단이 늦어지는 구간은 없다. */
    if (latch_log == true) {
        uartPrintf(HW_UART_CH_DEBUG,
                   "[FSM] DANGER held %u frames -> latched\r\n",
                   (unsigned int)FSM_LATCH_CONFIRM);
    }

    /*
     * 텔레메트리는 모든 출력 처리가 끝난 뒤 마지막에 보낸다.
     * uartWrite 는 blocking 이지만 8바이트 = 약 0.7ms 이고, 차단 동작은
     * 이미 fsmEnter 안에서 끝났으므로 안전 판정 지연에 영향이 없다.
     */
    flags = safetyFsmGetFlags();
    packetSendTelemetry((uint8_t)s_state, flags);
}

/* ==================================================================
 *  비전 판정 (Jetson 단계 + 면적 임계값 -> 단계)
 *
 *  두 경로를 모두 계산해서 **높은 쪽**을 택한다.
 *    (1) STATE  : Jetson analyzer 가 이미 내린 판정. 이것을 그대로 따르므로
 *                 Jetson 화면이 DANGER 면 STM32 도 반드시 DANGER 가 된다.
 *    (2) AREA   : 같은 임계값(safety_fsm.h)으로 STM32 가 다시 계산한 값.
 *                 Jetson 쪽 판정 로직이 바뀌거나 state 만 오염돼도
 *                 숫자만 보고 차단할 수 있는 독립 경로로 남겨 둔다.
 *  임계값이 같으므로 평상시 두 값은 일치하고, 어긋날 때만 안전한 쪽으로 붙는다.
 * ================================================================== */
static vision_level_t fsmEvalVision(const packet_cmd_t *p)
{
    vision_level_t lv;
    vision_level_t by_area;

    if (p->state == PKT_STATE_SENSOR_ERR) {
        /*
         * 영상측이 자기 고장을 보고한 경우. "누출 없음"이 아니라
         * "알 수 없음"이므로 정상으로 되돌리면 안 된다.
         * 짧으면 주의, 길어지면 감시 불능으로 보고 누출과 동급으로 올린다.
         */
        if (s_serr_cnt < FSM_SENSOR_ERR_LEAK_CNT) { s_serr_cnt++; }

        return (s_serr_cnt >= FSM_SENSOR_ERR_LEAK_CNT) ? LV_LEAK : LV_CAUTION;
    }
    s_serr_cnt = 0u;

    lv      = fsmLevelFromState(p->state);
    by_area = fsmLevelFromArea(p->area, p->spread);

    if (by_area > lv) { lv = by_area; }

    /* 충전 단자 침범은 면적과 무관하게 즉시 위험이다.
       Jetson 도 danger_overlap 이면 무조건 DANGER 지만, zone 은 STM32 가
       혼자서도 확인할 수 있는 사실이라 여기서 한 번 더 못을 박는다. */
    if (p->zone != 0u) { lv = LV_DANGER; }

    return lv;
}

/* Jetson 이 보낸 판정 단계를 그대로 옮긴다. 모르는 값은 올려 잡지 않는다 —
   면적 경로(fsmLevelFromArea)가 어차피 같은 임계값으로 다시 판정한다. */
static vision_level_t fsmLevelFromState(uint8_t state)
{
    switch (state) {
    case PKT_STATE_DANGER:     return LV_DANGER;
    case PKT_STATE_WARNING:    return LV_LEAK;
    case PKT_STATE_SMALL_LEAK: return LV_CAUTION;
    case PKT_STATE_NORMAL:
    default:                   return LV_NORMAL;
    }
}

/* 면적으로 직접 판정. 임계값은 Jetson config.yaml 과 같은 값이다. */
static vision_level_t fsmLevelFromArea(int16_t area, int16_t spread)
{
    vision_level_t lv;

    if      (area >= FSM_AREA_DANGER)  { lv = LV_DANGER;  }
    else if (area >= FSM_AREA_LEAK)    { lv = LV_LEAK;    }
    else if (area >= FSM_AREA_CAUTION) { lv = LV_CAUTION; }
    else                               { lv = LV_NORMAL;  }

    /*
     * 확산 확정 시 한 단계 승격. Jetson 의 spreading_escalates 와 같은 규칙이다
     * (SMALL_LEAK -> WARNING, WARNING -> DANGER). 면적이 임계 미만인 동안에는
     * Jetson 도 승격하지 않으므로 LV_NORMAL 은 올리지 않는다.
     */
    if ((spread >= FSM_SPREAD_ESCALATE) && (lv >= LV_CAUTION) && (lv < LV_DANGER)) {
        lv = (vision_level_t)((int)lv + 1);
    }

    return lv;
}

/* ------------------------------------------------------------------
 *  히스테리시스
 *  올릴 때는 즉시, 내릴 때만 3프레임(300ms)을 요구한다.
 *  비대칭인 이유 : 잘못 올리면 잠깐 멈추는 것으로 끝나지만,
 *  잘못 내리면 누출 중에 펌프가 다시 돌아간다.
 *  값과 근거는 safety_fsm.h 의 FSM_CONFIRM_* 주석에 있다.
 * ---------------------------------------------------------------- */
static vision_level_t fsmDebounce(vision_level_t target)
{
    uint8_t need;

    if (target == s_level) {
        s_cand     = target;
        s_cand_cnt = 0u;
        return s_level;
    }

    if (target != s_cand) {             /* 후보가 바뀌면 카운트 재시작 */
        s_cand     = target;
        s_cand_cnt = 0u;
    }
    s_cand_cnt++;

    if (target > s_level) {
        need = (target == LV_DANGER) ? FSM_CONFIRM_DANGER : FSM_CONFIRM_UP;
    } else {
        need = FSM_CONFIRM_DOWN;
    }

    if (s_cand_cnt >= need) {
        s_level    = target;
        s_cand_cnt = 0u;
    }

    return s_level;
}

/* ==================================================================
 *  상태 진입 동작
 *  규칙 : 차단(relayCut / relayCutAll / servoGotoSafe)을 항상 먼저,
 *         표시를 나중에, 로그(blocking UART)는 가장 마지막에.
 *
 *  servoGotoSafe() 는 와이퍼 모드까지 즉시 해제한다. 그래서 LEAK 이외의
 *  모든 경로가 별도 처리 없이 그대로 와이퍼 정지 경로가 된다 —
 *  닦는 것을 켜는 곳은 safetyFsmUpdate() 의 FSM_WIPE_CONFIRM 확인 한 곳뿐이다.
 * ================================================================== */
static void fsmEnter(fsm_state_t next)
{
    if (next == s_state) { return; }        /* 진입 동작은 전이 시 1회만 */

    switch (next) {
    case FSM_DANGER:
        /* relayCutAll 은 두 채널을 BSRR 단일 write 로 동시에 떨어뜨린다.
           시간차 차단으로 "도크 전원만 살아있는" 구간을 만들지 않는다.

           래치는 여기서 걸지 않는다. 차단은 즉시 하되, 사람이 B1 을 눌러야
           풀리는 상태로 굳히는 것은 DANGER 가 FSM_LATCH_CONFIRM 만큼 유지된
           뒤에 safetyFsmUpdate() 가 한다. 웹캠 앞을 스친 손 때문에 매번
           래치가 걸리는 것을 막기 위한 분리다. */
        relayCutAll();
        servoGotoSafe();
        break;

    case FSM_COMM_TRIP:
        /* 이쪽은 즉시 래치한다. FSM_COMM_TRIP_MS(1.5s) 두절을 이미 확인한
           뒤에 들어오는 상태라 그 자체가 시간 확정된 판정이다. */
        relayCutAll();
        servoGotoSafe();
        s_latched = true;                   /* 사람이 확인할 때까지 유지 */
        break;

    case FSM_LEAK:
        /* 세정 펌프만 끊는다. 도크 전원은 유지한다.

           **여기서 와이퍼를 켜지 않는다.** 진입 즉시 닦으면 추론이 LEAK 과
           CAUTION 사이를 오갈 때마다 기동해 SG90 이 계속 돌아간다. 기동은
           LEAK 이 FSM_WIPE_CONFIRM(5s) 연속 유지된 뒤 safetyFsmUpdate() 가
           한 번만 시킨다 — DANGER 의 차단/래치 분리와 같은 구조다.
           서보는 안전 액추에이터가 아니므로 늦춰도 여유가 줄지 않는다.

           서보를 PARK 로 되돌리지도 않는다 : LEAK 으로 들어오는 모든 경로
           (NORMAL/CAUTION/DANGER/COMM_WARN/COMM_TRIP/INIT)가 servoGotoSafe() 를
           거쳤으므로 이 시점의 서보는 항상 PARK 에 멈춰 있다.

           닦는 것은 LEAK 에서만 한다. CAUTION 은 펌프가 아직 통전 상태라
           뿌리면서 닦는 모순이 된다. */
        relayCut(HW_RELAY_CH_PUMP);
        break;

    case FSM_COMM_WARN:
        /* 같은 차단이지만 와이퍼는 돌리지 않는다. 통신 경고는 "지금 못 보고
           있다" 는 뜻이라, 어디를 닦고 있는지 확인할 수 없는 상태다.
           감시 없이 세정도 청소도 계속하지 않는다. */
        relayCut(HW_RELAY_CH_PUMP);
        servoGotoSafe();
        break;

    case FSM_NORMAL:
    case FSM_CAUTION:
        /* 와이퍼를 먼저 세워 PARK 로 보낸 뒤 전원을 붙인다. */
        servoGotoSafe();
        relayEnable(HW_RELAY_CH_DOCK);
        relayEnable(HW_RELAY_CH_PUMP);
        break;

    case FSM_INIT:
    default:
        relayCutAll();
        servoGotoSafe();
        break;
    }

    /* 표시. 점멸/비프 타이밍은 10ms 슬롯의 ledUpdate/buzzerUpdate 가 만든다. */
    switch (next) {
    case FSM_NORMAL:    ledSetPattern(LEDP_NORMAL);    buzzerSetMode(BUZZER_OFF);   break;
    case FSM_CAUTION:   ledSetPattern(LEDP_CAUTION);   buzzerSetMode(BUZZER_SHORT); break;
    case FSM_LEAK:      ledSetPattern(LEDP_LEAK);      buzzerSetMode(BUZZER_SLOW);  break;
    case FSM_DANGER:    ledSetPattern(LEDP_DANGER);    buzzerSetMode(BUZZER_FAST);  break;
    case FSM_COMM_WARN: ledSetPattern(LEDP_COMM_WARN); buzzerSetMode(BUZZER_SLOW);  break;
    case FSM_COMM_TRIP: ledSetPattern(LEDP_COMM_TRIP); buzzerSetMode(BUZZER_FAST);  break;
    case FSM_INIT:
    default:            ledSetPattern(LEDP_INIT);      buzzerSetMode(BUZZER_OFF);   break;
    }

    {
        const packet_cmd_t *p    = packetGetLast();
        fsm_state_t         prev = s_state;

        s_state = next;

        uartPrintf(HW_UART_CH_DEBUG, "[FSM] %s -> %s (area=%d spread=%d zone=%d)\r\n",
                   safetyFsmGetName(prev), safetyFsmGetName(next),
                   (int)p->area, (int)p->spread, (int)p->zone);
    }
}

/* ------------------------------------------------------------------
 *  래치 해제 조건
 *  버튼만으로는 풀리지 않는다. 원인이 사라진 것이 확인되어야 한다.
 * ---------------------------------------------------------------- */
static bool fsmResetAllowed(uint32_t age, const packet_cmd_t *p)
{
    if (age >= FSM_COMM_WARN_MS)            { return false; }   /* 통신 회복 필요 */
    if (p->state == PKT_STATE_SENSOR_ERR)   { return false; }
    if (p->zone != 0u)                      { return false; }
    if (p->area >= FSM_AREA_LEAK)           { return false; }

    /* Jetson 이 아직 WARNING 이상을 띄우고 있으면 면적이 잠깐 내려가도 안 푼다. */
    if (fsmLevelFromState(p->state) >= LV_LEAK) { return false; }

    return true;
}

fsm_state_t safetyFsmGetState(void) { return s_state; }
bool        safetyFsmIsLatched(void){ return s_latched; }

uint8_t safetyFsmGetFlags(void)
{
    uint8_t flags = 0u;

    if (s_latched == true) { flags |= PKT_FLAG_LATCHED; }
    if (s_comm_ok == true) { flags |= PKT_FLAG_COMM_OK; }

    return flags;
}

const char *safetyFsmGetName(fsm_state_t s)
{
    return (s < FSM_MAX) ? s_name[s] : "?";
}
