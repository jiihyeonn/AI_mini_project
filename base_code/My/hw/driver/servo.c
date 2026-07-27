#include "servo.h"

static uint8_t servo_deg = HW_SERVO_ANGLE_CLOSED;

bool servoInit(void)
{
    if (HAL_TIM_PWM_Start(&HW_SERVO_TIM, HW_SERVO_CH) != HAL_OK) {
        return false;
    }
    servoSetAngle(HW_SERVO_ANGLE_CLOSED);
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

void servoGotoSafe(void)
{
    servoSetAngle(HW_SERVO_ANGLE_CLOSED);
}
