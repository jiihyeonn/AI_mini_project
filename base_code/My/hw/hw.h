#ifndef __HW_HW_H__
#define __HW_HW_H__

#include "hw_def.h"

/* 드라이버 헤더를 모으는 일은 이 파일 하나가 담당한다.
   ap 계층은 hw.h 만 include 하면 모든 드라이버를 쓸 수 있다. */
#include "led.h"
#include "relay.h"
#include "buzzer.h"
#include "servo.h"
#include "button.h"
#include "uart.h"

bool     hwInit(void);

/* 시스템 시간. 나중에 SysTick 대신 하드웨어 타이머로 바꾸더라도
   이 함수 하나만 고치면 상위 코드는 영향받지 않는다. */
uint32_t millis(void);

#endif /* __HW_HW_H__ */
