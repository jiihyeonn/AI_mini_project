#include "servo.h"

static uint8_t      servo_deg  = HW_SERVO_ANGLE_PARK;

static servo_mode_t servo_mode = SERVO_MODE_HOLD;
static uint8_t      wipe_goal  = HW_SERVO_ANGLE_WIPE_R;  /* 이번 스트로크의 끝점 */
static uint32_t     wipe_cycle = 0u;                     /* 완료한 왕복 수       */
static uint32_t     wipe_prev  = 0u;                     /* 마지막 스텝 시각     */

static void servoStep(void);

bool servoInit(void)
{
    /*
     * PWM 주기를 여기서 확정한다.
     * TIM2 는 32비트라 CubeMX 가 ARR 을 0xFFFFFFFF 로 두면 주기가 20ms 가
     * 아니라 약 71분이 되어 서보가 신호를 아예 인식하지 못한다.
     * .ioc 를 고쳐도 좋지만, 재생성 여부와 무관하게 동작하도록 코드에서도
     * 못을 박아둔다. (PSC=83 은 CubeMX 값이 맞으므로 1tick = 1us)
     */
    __HAL_TIM_SET_AUTORELOAD(&HW_SERVO_TIM, HW_SERVO_ARR);
    __HAL_TIM_SET_COUNTER(&HW_SERVO_TIM, 0u);

    /* 펄스를 먼저 안전측으로 실어두고 출력을 켠다.
       순서가 바뀌면 첫 주기에 이전 CCR 값으로 한 번 튈 수 있다. */
    servoGotoSafe();

    if (HAL_TIM_PWM_Start(&HW_SERVO_TIM, HW_SERVO_CH) != HAL_OK) {
        return false;
    }
    return true;
}

void servoSetAngle(uint8_t deg)
{
    uint32_t pulse_us;

    if (deg > HW_SERVO_ANGLE_MAX) {
        deg = HW_SERVO_ANGLE_MAX;       /* 기구부 파손 방지 clamping */
    }

    /*
     * 타이머 1tick = 1us 로 맞춰뒀으므로 CCR 값이 곧 펄스폭(us)이다.
     * float 을 쓰지 않고 정수 연산만으로 처리한다.
     */
    pulse_us = (uint32_t)HW_SERVO_PULSE_MIN_US
             + (((uint32_t)deg
                 * (HW_SERVO_PULSE_MAX_US - HW_SERVO_PULSE_MIN_US))
                / HW_SERVO_ANGLE_MAX);

    __HAL_TIM_SET_COMPARE(&HW_SERVO_TIM, HW_SERVO_CH, pulse_us);
    servo_deg = deg;
}

uint8_t servoGetAngle(void)
{
    return servo_deg;
}

/* ==================================================================
 *  와이퍼
 * ================================================================== */
void servoSetMode(servo_mode_t mode)
{
    if (mode == servo_mode) {
        return;                         /* 진행 중인 스윙을 리셋하지 않는다 */
    }

    servo_mode = mode;

    if (mode == SERVO_MODE_WIPE) {
        /* PARK(0도) 쪽에서 출발하므로 첫 스트로크는 R 방향이다.
           왕복 수는 여기서 0 으로 되돌린다 — 다시 WIPE 로 들어올 때마다
           HW_SERVO_WIPE_MAX_CYCLES 왕복을 처음부터 센다는 뜻이다.
           언제 다시 부를지는 FSM 이 정한다(FSM_WIPE_CONFIRM). */
        wipe_goal  = HW_SERVO_ANGLE_WIPE_R;
        wipe_cycle = 0u;
    }
}

servo_mode_t servoGetMode(void)
{
    return servo_mode;
}

void servoUpdate(uint32_t now)
{
    if (servo_mode != SERVO_MODE_WIPE) {
        return;
    }

    /* 반드시 (now - prev) 형태로만 뺀다. millis 오버플로(약 49.7일) 구간에서도
       unsigned 뺄셈은 경과 시간이 정확히 나온다. */
    if ((now - wipe_prev) < HW_SERVO_WIPE_TICK_MS) {
        return;
    }

    /* ap.c 의 슬롯처럼 누적(prev += TICK)하지 않고 대입하는 이유 :
       와이퍼 기동 시각이 임의라 누적식은 첫 틱에서 수천 틱이 밀린 것으로
       계산되어 한 번에 끝점까지 튄다. 여기서는 10ms 지터가 무해하다. */
    wipe_prev = now;

    servoStep();
}

/* 목표각까지 HW_SERVO_WIPE_STEP_DEG 씩 나눠 간다.
   끝점에 닿으면 반대편을 새 목표로 삼고, L 로 돌아온 것을 1왕복으로 센다. */
static void servoStep(void)
{
    int cur  = (int)servo_deg;
    int goal = (int)wipe_goal;
    int step = (int)HW_SERVO_WIPE_STEP_DEG;
    int next;

    if (cur < goal) {
        next = ((goal - cur) > step) ? (cur + step) : goal;
    } else if (cur > goal) {
        next = ((cur - goal) > step) ? (cur - step) : goal;
    } else {
        next = goal;
    }

    servoSetAngle((uint8_t)next);

    if (next != goal) {
        return;                         /* 아직 스트로크 중 */
    }

    if (wipe_goal == (uint8_t)HW_SERVO_ANGLE_WIPE_L) {
        wipe_goal = HW_SERVO_ANGLE_WIPE_R;
        wipe_cycle++;

        /* 왕복 제한. 여기서 멈춰도 펌프는 이미 끊겨 있으므로 안전에는
           영향이 없다 — 서보를 태우지 않기 위한 제한이다. */
        if (wipe_cycle >= HW_SERVO_WIPE_MAX_CYCLES) {
            servoGotoSafe();
        }
    } else {
        wipe_goal = HW_SERVO_ANGLE_WIPE_L;
    }
}

void servoGotoSafe(void)
{
    /* 모드를 먼저 끈다. 순서가 바뀌면 PARK 로 보낸 직후의 servoUpdate() 가
       한 스텝 더 밀어내 와이퍼가 대기 위치에서 한 번 움찔한다. */
    servo_mode = SERVO_MODE_HOLD;
    servoSetAngle(HW_SERVO_ANGLE_PARK);
}
