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
/* 논리 채널 인덱스 (Day1 셀프테스트 개별 제어용) */
#define HW_LED_CH_GREEN    0
#define HW_LED_CH_YELLOW   1
#define HW_LED_CH_RED      2
#define HW_LED_CH_MAX      3
#define      HW_LED_BLINK_PERIOD_MS     250

/* 하트비트(온보드 LD2, PA5)는 상태 LED 와 포트가 달라 채널 배열에 섞을 수
   없다. ledWrite() 가 아니라 ledHeartbeatToggle() 로 따로 다룬다. */

/* ── 상태 LED : 녹 PB12 / 황 PB13 / 적 PB14 (연속 비트) ────────────────
 * 3개를 연속 비트에 둔 이유: FSM 상태 전환 시 BSRR 단일 write 로 3개를
 * 원자적으로 갱신하기 위함. (중간 상태 = 모순 표시 방지) */
#define HW_LED_PORT        GPIOB
#define HW_LED_G_PIN       GPIO_PIN_12
#define HW_LED_Y_PIN       GPIO_PIN_13
#define HW_LED_R_PIN       GPIO_PIN_14
#define HW_LED_ALL_MASK    (HW_LED_G_PIN | HW_LED_Y_PIN | HW_LED_R_PIN)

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
/* TIM2 : PSC=83, ARR=19999 -> 1tick = 1us, 주기 20ms(50Hz)
 * TIM2 는 32비트 타이머라 CubeMX 기본 ARR(0xFFFFFFFF)이 그대로 남으면
 * PWM 주기가 약 71분이 되어 SG90 이 전혀 움직이지 않는다.
 * servoInit() 이 이 값으로 ARR 을 확정한다(.ioc 상태와 무관하게 동작). */
#define _USE_HW_SERVO
#define      HW_SERVO_TIM               htim2
#define      HW_SERVO_CH                TIM_CHANNEL_1
#define      HW_SERVO_ARR               19999u
#define      HW_SERVO_PULSE_MIN_US      500
#define      HW_SERVO_PULSE_MAX_US      2400
#define      HW_SERVO_ANGLE_MAX         180

/* 서보는 밸브가 아니라 **와이퍼**다 (휴지를 물려 누출액을 닦는다).
 * 세정액 차단은 펌프 릴레이(HW_RELAY_CH_PUMP)가 전담하므로, 서보가
 * 움직이는 동안에도 차단 여유는 줄지 않는다.
 *
 * PARK 는 닦지 않을 때의 대기 위치이자 안전측 위치다(servoGotoSafe).
 * L/R 은 반드시 실제 기구부 가동 범위 안에서 잡는다 — 끝에서 벽에 닿으면
 * SG90 이 스톨되어 전류가 계속 흐르고 기어가 갈린다.
 *
 * L 을 PARK 와 같은 0도로 둔 것은 의도다 : 한 번의 닦기를 "0도 <-> 150도
 * 왕복" 으로 정의했기 때문에, 마지막 왕복이 끝나는 지점이 곧 대기 위치가
 * 되어 servoGotoSafe() 가 추가로 움직일 거리가 없다. */
#define      HW_SERVO_ANGLE_PARK        0
#define      HW_SERVO_ANGLE_WIPE_L      0
#define      HW_SERVO_ANGLE_WIPE_R      150

/* 스윙 속도 = STEP_DEG / TICK_MS = 3도 / 20ms = 150 deg/s.
 * 목표각을 한 번에 던지지 않고 나눠 가는 이유 : SG90 이 최대 속도로 튀면
 * 돌입 전류가 스파이크치고 물려둔 휴지가 떨어져 나간다.
 * TICK_MS 는 ap 의 10ms 슬롯의 배수여야 한다(아니면 실제 주기가 반올림된다). */
#define      HW_SERVO_WIPE_STEP_DEG     3u
#define      HW_SERVO_WIPE_TICK_MS      20u

/* 한 번의 "닦기" 를 이루는 왕복 횟수. 0 -> 150 -> 0 이 1왕복이며
 * 약 2초다(150도 x 2스트로크 / 150deg/s).
 *
 * LEAK 이 유지되는 내내 닦지 않는 이유 : SG90 은 플라스틱 기어라 연속
 * 구동하면 탄다. 그리고 닦는 목적은 "고인 액을 한 번 걷어내는 것" 이지
 * 계속 문지르는 것이 아니다. 이만큼 닦으면 PARK 로 돌아가 멈추고, 상태가
 * LEAK 을 벗어났다 다시 들어와 FSM_WIPE_CONFIRM 을 다시 채울 때만 또 닦는다
 * (재기동 판단은 servo 가 아니라 safety_fsm.c 가 한다). */
#define      HW_SERVO_WIPE_MAX_CYCLES   1u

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

/*
 * 채널별 보드레이트.
 *  DEBUG : ST-Link VCP 는 호스트가 맞춰주므로 115200 그대로.
 *  LINK  : HC-06 의 "유선 UART 핀" 속도에 맞춰야 한다. 공장 초기값이 9600 이다.
 *
 * 주의 - Pi 쪽 ./server 인자의 115200 은 이 값과 무관하다.
 * /dev/rfcomm0 은 블루투스 소켓이라 termios 보드레이트를 무시한다.
 * 실제로 물리적 속도를 결정하는 건 HC-06 의 설정값과 여기 이 값 둘뿐이다.
 * HC-06 을 AT+BAUD8 로 115200 에 맞췄다면 여기도 115200 으로 바꿀 것.
 */
#define      HW_UART_BAUD_DEBUG         115200
#define      HW_UART_BAUD_LINK          9600

#endif /* __HW_HW_DEF_H__ */
