#ifndef __HW_DRIVER_SERVO_H__
#define __HW_DRIVER_SERVO_H__

#include "hw_def.h"

/*
 * 서보는 세정액 밸브가 아니라 **와이퍼**다 — 암에 휴지를 물려 누출액을 닦는다.
 * 세정액 차단은 펌프 릴레이(HW_RELAY_CH_PUMP)가 전담한다.
 *
 * 드라이버는 각도와 스윙 타이밍만 안다. 어느 상태에서 닦을지는 모른다.
 */
typedef enum {
    SERVO_MODE_HOLD = 0,    /* 현재 각도 유지 (기본)                    */
    SERVO_MODE_WIPE         /* L <-> R 왕복 후 자동 정지. LEAK 지속 시 1회 */
} servo_mode_t;

bool         servoInit(void);
void         servoSetAngle(uint8_t deg);    /* 0 ~ 180, 범위 밖은 clamping */
uint8_t      servoGetAngle(void);

/* 와이퍼 모드 지정. FSM 은 LEAK 이 FSM_WIPE_CONFIRM 만큼 유지됐을 때 1회만
   부르고, 실제 스윙 타이밍은 ap 계층의 10ms 슬롯에서 servoUpdate() 가
   만든다 (LED/부저와 같은 방식). HW_SERVO_WIPE_MAX_CYCLES 왕복이 끝나면
   스스로 PARK 로 돌아가 멈추므로, 멈추라고 따로 부를 필요가 없다. */
void         servoSetMode(servo_mode_t mode);
servo_mode_t servoGetMode(void);

/* 스윙 처리. ap 계층에서 10ms 주기로 호출한다. */
void         servoUpdate(uint32_t now);

/* 안전측(PARK) 복귀. 와이퍼 모드를 **즉시** 해제하므로, 이미 servoGotoSafe()
   를 부르고 있는 모든 차단 경로가 그대로 와이퍼 정지 경로가 된다.
   (DANGER / COMM_TRIP / COMM_WARN / INIT / 셀프테스트 단계 전환) */
void         servoGotoSafe(void);

#endif /* __HW_DRIVER_SERVO_H__ */
