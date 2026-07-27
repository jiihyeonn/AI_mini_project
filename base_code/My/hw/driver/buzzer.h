#ifndef __HW_DRIVER_BUZZER_H__
#define __HW_DRIVER_BUZZER_H__

#include "hw_def.h"

typedef enum {
    BUZZER_OFF = 0,
    BUZZER_SHORT,       /* 짧게 1회 (부팅 완료)              */
    BUZZER_SLOW,        /* 1초 주기  (누출확정 / 통신오류)   */
    BUZZER_FAST,        /* 200ms 주기 (위험)                 */
    BUZZER_CONT         /* 연속음                            */
} buzzer_mode_t;

bool buzzerInit(void);
void buzzerSetMode(buzzer_mode_t mode);

/* 비프 패턴 처리. ap 계층에서 10ms 주기로 호출한다. */
void buzzerUpdate(void);

#endif /* __HW_DRIVER_BUZZER_H__ */
