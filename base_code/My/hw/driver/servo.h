#ifndef __HW_DRIVER_SERVO_H__
#define __HW_DRIVER_SERVO_H__

#include "hw_def.h"

bool    servoInit(void);
void    servoSetAngle(uint8_t deg);     /* 0 ~ 180, 범위 밖은 clamping */
uint8_t servoGetAngle(void);
void    servoGotoSafe(void);            /* 안전측(밸브 닫힘) 위치 */

#endif /* __HW_DRIVER_SERVO_H__ */
