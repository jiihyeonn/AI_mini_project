#ifndef LED_H
#define LED_H

#include "hw_def.h"

/* =============================================================================
 *  상태 LED 드라이버 (3색: 녹 PB12 / 황 PB13 / 적 PB14)
 *
 *  4색(녹·황·주황·적) -> 3색(녹·황·적)으로 축소되면서, 7개 FSM 상태를
 *  "색 + 점멸 패턴"의 조합으로 구분한다. safety_fsm 은 상태가 바뀔 때
 *  ledSetPattern() 을 1회 호출하고, 실제 점멸 타이밍은 ledUpdate() 가
 *  10ms 슬롯에서 만들어 준다. (상태 판정과 표시 타이밍의 분리)
 * ========================================================================== */

typedef enum {
    LEDP_INIT = 0,   /* 녹·황·적 동시 점멸  — 초기화/통신 미확립          */
    LEDP_NORMAL,     /* 녹 상시             — 정상                        */
    LEDP_CAUTION,    /* 황 상시             — 미량 누출(주의)             */
    LEDP_LEAK,       /* 황 점멸             — 누출 확정(펌프 차단·밸브 닫힘) */
    LEDP_DANGER,     /* 적 빠른 점멸        — 위험(도크 차단·래치)         */
    LEDP_COMM_WARN,  /* 황↔적 교대          — 통신 경고                    */
    LEDP_COMM_TRIP,  /* 적 빠른 점멸        — 통신 두절 차단(래치)         */
    LEDP_MAX
} LedPattern;

void ledInit(void);
void ledSetPattern(LedPattern p);        /* 상태 진입 시 1회 호출        */
void ledUpdate(uint32_t now_ms);         /* 10ms 슬롯에서 매번 호출      */
void ledWrite(uint8_t ch, uint8_t on);   /* Day1 셀프테스트 개별 제어    */

/* 하트비트(온보드 LD2, PA5). 상태 LED 와 포트가 달라 채널 배열에 섞지 않고
   별도 함수로 둔다. 메인 루프가 살아있다는 신호이므로 FSM 상태와 무관하다. */
void ledHeartbeatToggle(void);

#endif /* LED_H */
