#ifndef __HW_DRIVER_BUTTON_H__
#define __HW_DRIVER_BUTTON_H__

#include "hw_def.h"

bool buttonInit(void);

/* 샘플링 + 에지 판정. ap 계층에서 10ms 주기로 호출한다. */
void buttonUpdate(void);

/* 눌림 이벤트를 1회 소비한다. 읽으면 플래그가 지워진다. */
bool buttonGetPressed(uint8_t ch);

/* 현재 눌려 있는 상태인지 (길게 누르기 판정용) */
bool buttonIsHeld(uint8_t ch);

#endif /* __HW_DRIVER_BUTTON_H__ */
