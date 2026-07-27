#ifndef __HW_DRIVER_LED_H__
#define __HW_DRIVER_LED_H__

#include "hw_def.h"

typedef enum {
    LED_PATTERN_OFF = 0,
    LED_PATTERN_INIT,       /* 부팅 셀프테스트 : 전체 점멸       */
    LED_PATTERN_NORMAL,     /* 정상       : 녹 상시              */
    LED_PATTERN_CAUTION,    /* 주의       : 황 상시              */
    LED_PATTERN_LEAK,       /* 누출확정   : 주황 상시            */
    LED_PATTERN_DANGER,     /* 위험(래치) : 적 점멸              */
    LED_PATTERN_COMM_ERR    /* 통신오류   : 황+적 교대 점멸      */
} led_pattern_t;

bool ledInit(void);

/* 개별 채널 제어 (하트비트, 디버깅용) */
void ledOn(uint8_t ch);
void ledOff(uint8_t ch);
void ledToggle(uint8_t ch);

/* FSM 상태 표시. 상태 LED 4개를 한 번에 원자적으로 갱신한다. */
void ledSetPattern(led_pattern_t pattern);
led_pattern_t ledGetPattern(void);

/* 점멸 처리. ap 계층에서 10ms 주기로 호출한다. */
void ledUpdate(void);

#endif /* __HW_DRIVER_LED_H__ */
