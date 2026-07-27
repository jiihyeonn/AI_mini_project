#ifndef __HW_DRIVER_UART_H__
#define __HW_DRIVER_UART_H__

#include "hw_def.h"

/*
 * 짐벌 프로젝트의 uart API 를 그대로 유지하되 다채널로 확장했다.
 *   ch 0 : HW_UART_CH_DEBUG (USART2, ST-Link VCP)
 *   ch 1 : HW_UART_CH_LINK  (USART1, 라즈베리파이 / HC-06)
 *
 * RTOS 를 쓰지 않으므로 큐 대신 링버퍼를 쓴다.
 * FreeRTOS 로 전환하려면 이 파일의 내부 구현만 osMessageQueue 로
 * 바꾸면 되고, ap 계층 코드는 한 줄도 손댈 필요가 없다.
 */

bool     uartInit(void);
bool     uartOpen(uint8_t ch, uint32_t baudrate);
bool     uartClose(uint8_t ch);

uint32_t uartAvailable(uint8_t ch);
uint8_t  uartRead(uint8_t ch);              /* 논블로킹. 호출 전 uartAvailable 확인 */
uint32_t uartWrite(uint8_t ch, uint8_t *p_data, uint32_t length);
uint32_t uartPrintf(uint8_t ch, const char *fmt, ...);

uint32_t uartGetOverflowCount(uint8_t ch);  /* 링버퍼 오버플로 진단용 */

#endif /* __HW_DRIVER_UART_H__ */
