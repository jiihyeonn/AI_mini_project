#ifndef __HW_HW_DEF_H__
#define __HW_HW_DEF_H__

#include "def.h"

/* -------------------------------------------------------------------
 * CubeMX 가 생성한 헤더는 이 파일에서만 끌어온다.
 * 각 드라이버는 hw_def.h 하나만 include 하면 HAL 에 접근할 수 있다.
 *
 * 주의 : 여기에 자체 드라이버 헤더(led.h, uart.h ...)를 넣으면
 *        드라이버 -> hw_def.h -> 드라이버 순환 참조가 생긴다.
 *        드라이버 헤더를 모으는 일은 hw.h 가 담당한다.
 * ----------------------------------------------------------------- */
#include "main.h"
#include "gpio.h"
#include "usart.h"
#include "tim.h"

/* ===================================================================
 * 보드 : NUCLEO-F411RE
 * 핀이 바뀌면 이 파일만 수정한다. 드라이버 .c 는 손대지 않는다.
 * =================================================================== */

/* ---------------------------- LED ---------------------------- */
#define _USE_HW_LED
#define      HW_LED_MAX_CH              5
#define      HW_LED_CH_GREEN            0
#define      HW_LED_CH_YELLOW           1
#define      HW_LED_CH_ORANGE           2
#define      HW_LED_CH_RED              3
#define      HW_LED_CH_HEARTBEAT        4
#define      HW_LED_BLINK_PERIOD_MS     250

#define LED_STATUS_PORT                 GPIOB
#define LED_GREEN_PIN                   GPIO_PIN_12
#define LED_YELLOW_PIN                  GPIO_PIN_13
#define LED_ORANGE_PIN                  GPIO_PIN_14
#define LED_RED_PIN                     GPIO_PIN_15
#define LED_STATUS_ALL_MSK  (LED_GREEN_PIN | LED_YELLOW_PIN | LED_ORANGE_PIN | LED_RED_PIN)

#define LED_HEARTBEAT_PORT              GPIOA
#define LED_HEARTBEAT_PIN               GPIO_PIN_5

/* --------------------------- RELAY --------------------------- */
/* 부하는 반드시 NO(Normally Open) 접점에 연결한다.
   코일 여자 시에만 통전 -> MCU 정지/단선 시 자동 차단(de-energize to trip) */
#define _USE_HW_RELAY
#define      HW_RELAY_MAX_CH            2
#define      HW_RELAY_CH_PUMP           0   /* 세정펌프 */
#define      HW_RELAY_CH_DOCK           1   /* 도크전원 */
#define      HW_RELAY_ACTIVE_LOW        1   /* 모듈 실물 확인 후 0/1 조정 */

#define RELAY_PORT                      GPIOC
#define RELAY_PUMP_PIN                  GPIO_PIN_0
#define RELAY_DOCK_PIN                  GPIO_PIN_1
#define RELAY_ALL_MSK       (RELAY_PUMP_PIN | RELAY_DOCK_PIN)

/* --------------------------- BUZZER -------------------------- */
#define _USE_HW_BUZZER
#define      HW_BUZZER_TIM              htim3
#define      HW_BUZZER_CH               TIM_CHANNEL_1

/* --------------------------- SERVO --------------------------- */
/* TIM2 : PSC=83, ARR=19999 -> 1tick = 1us, 주기 20ms(50Hz) */
#define _USE_HW_SERVO
#define      HW_SERVO_TIM               htim2
#define      HW_SERVO_CH                TIM_CHANNEL_1
#define      HW_SERVO_PULSE_MIN_US      500
#define      HW_SERVO_PULSE_MAX_US      2400
#define      HW_SERVO_ANGLE_MAX         180
#define      HW_SERVO_ANGLE_CLOSED      0
#define      HW_SERVO_ANGLE_OPEN        90

/* --------------------------- BUTTON -------------------------- */
#define _USE_HW_BUTTON
#define      HW_BUTTON_MAX_CH           1
#define      HW_BUTTON_CH_RESET         0
#define      HW_BUTTON_DEBOUNCE_CNT     3   /* 10ms x 3 = 30ms */

#define BUTTON_RESET_PORT               GPIOC
#define BUTTON_RESET_PIN                GPIO_PIN_13
#define BUTTON_RESET_ON_STATE           GPIO_PIN_RESET  /* 풀업 -> 누르면 LOW */

/* ---------------------------- UART --------------------------- */
#define _USE_HW_UART
#define      HW_UART_MAX_CH             2
#define      HW_UART_CH_DEBUG           0   /* USART2 : ST-Link VCP */
#define      HW_UART_CH_LINK            1   /* USART1 : 라즈베리파이 / HC-06 */
#define      HW_UART_RX_BUF_LEN         256 /* 반드시 2의 거듭제곱 */
#define      HW_UART_TX_TIMEOUT         50

#endif /* __HW_HW_DEF_H__ */
