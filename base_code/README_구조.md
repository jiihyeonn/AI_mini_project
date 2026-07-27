# Leak Guard — STM32F411 계층 구조

## 폴더 구조

```
src/
├── ap/
│   ├── ap.h            apInit(), apMain()
│   └── ap.c            슈퍼루프 + 10ms/100ms 스케줄러 + Day1 셀프테스트
│                       (Day2 : packet.c, safety_fsm.c 가 여기에 추가된다)
├── common/
│   └── def.h           표준 라이브러리 헤더만
└── hw/
    ├── hw_def.h        핀맵 + 채널 정의 + CubeMX 생성 헤더
    ├── hw.h            드라이버 헤더 집합 + hwInit(), millis()
    ├── hw.c
    └── driver/
        ├── led.h/.c        상태 LED 4 + 하트비트 1
        ├── relay.h/.c      릴레이 2채널 (Fail-safe)
        ├── buzzer.h/.c     경보 부저 (TIM3 PWM)
        ├── servo.h/.c      SG90 (TIM2 PWM)
        ├── button.h/.c     Reset 버튼 디바운싱
        └── uart.h/.c       2채널 링버퍼 UART
```

## 헤더 포함 규칙 (순환 참조 방지)

```
def.h        <- 아무것도 include 하지 않는다 (표준 라이브러리만)
hw_def.h     <- def.h + CubeMX 헤더(main/gpio/usart/tim) + 핀맵
driver/*.h   <- hw_def.h 만
hw.h         <- hw_def.h + 모든 driver/*.h
ap.h         <- hw.h
```

원본 짐벌 코드는 hw_def.h 가 uart.h 를 include 하고,
uart.h 가 다시 hw_def.h 를 include 하는 순환 구조였다.
인클루드 가드 덕에 컴파일은 되지만, 어느 파일을 먼저 컴파일하느냐에 따라
선언이 안 보이는 경우가 생긴다. 위 규칙은 완전한 단방향이다.

## CubeIDE 설정

1. 프로젝트에 src 폴더를 복사한다.
2. Project > Properties > C/C++ General > Paths and Symbols > Includes
   에 아래 3개를 추가한다 (GNU C 선택 후 Add, Is a workspace path 체크).
   - src/common
   - src/hw
   - src/hw/driver
   - src/ap
3. Source Location 탭에서 src 폴더가 소스 경로에 포함되어 있는지 확인한다.

## main.c 수정

```c
/* USER CODE BEGIN Includes */
#include "ap.h"
/* USER CODE END Includes */

int main(void)
{
  HAL_Init();
  SystemClock_Config();
  MX_GPIO_Init();
  MX_USART1_UART_Init();
  MX_USART2_UART_Init();
  MX_TIM2_Init();
  MX_TIM3_Init();

  /* USER CODE BEGIN 2 */
  apInit();
  apMain();          /* 리턴하지 않는다 */
  /* USER CODE END 2 */

  while (1) { }
}
```

## FreeRTOS 로 전환하고 싶다면

바꿔야 하는 파일은 두 개뿐이다.

- uart.c : 링버퍼 -> osMessageQueue (짐벌 프로젝트 코드 그대로 재사용 가능)
- ap.c   : apMain 의 슬롯 비교문 -> osDelay 기반 태스크로 분리

driver 계층의 led/relay/servo/buzzer/button 은 전혀 수정하지 않아도 된다.
계층을 나눈 목적이 바로 이것이다.

## Day1 검증 절차

온보드 파란 버튼(B1)을 누를 때마다 다음 단계로 넘어간다.
디버그 UART(115200)로 현재 단계 이름이 출력된다.

0. LED GREEN
1. LED YELLOW
2. LED ORANGE
3. LED RED BLINK
4. BUZZER
5. RELAY PUMP  (멀티미터로 접점 도통 확인)
6. RELAY DOCK
7. SERVO SWEEP (1초 간격 왕복)
8. DONE

전 단계 통과 + 온보드 LD2가 끊김 없이 깜빡이면 Day1 DoD 달성이다.
