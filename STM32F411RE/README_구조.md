# Leak Guard — 시스템 구조 문서

전기차 세정 도크의 **누출 감지 & 페일세이프 차단** 시스템입니다.
영상 판정은 Jetson 이, 중계·로깅은 Raspberry Pi 가, **실제 차단 동작은 STM32** 가 담당합니다.

이 문서는 **STM32 펌웨어(`My/`)** 를 중심으로, 링크 프로토콜과 host 쪽 연동까지 함께 설명합니다.

---

## 1. 전체 시스템 구성

```
 ┌──────────────┐   TCP (텍스트 1줄)   ┌──────────────┐   UART/HC-06 (12B 바이너리+CRC)  ┌──────────────┐
 │   Jetson     │ ──────────────────▶ │ Raspberry Pi │ ──────────────────────────────▶ │    STM32     │
 │  (Python)    │  "state area        │   server.c   │   55 AA 07 SEQ ...              │  F411RE      │
 │  영상 추론    │   spread zone\n"    │  중계 + 로그  │ ◀────────────────────────────── │  안전 FSM     │
 └──────────────┘                     └──────────────┘   텔레메트리 8B (A5 5A ...)      └──────────────┘
                                                                                              │
                                                                              ┌───────────────┼───────────────┐
                                                                          릴레이 2ch       서보(밸브)      LED3 + 부저
                                                                       (펌프 / 도크전원)                   + 디버그 UART
```

| 노드 | 코드 | 역할 |
| --- | --- | --- |
| **Jetson** | Python 전송 스크립트 (**이 저장소에 없음** — Jetson 로컬에 있음) | 영상 추론 → 판정값을 TCP 텍스트로 Pi 에 전송 |
| **Raspberry Pi** | `raspberry_code/server.c` | TCP 수신 → 12B CRC 패킷으로 포장 → STM32 전송, 텔레메트리 수신·로그 |
| **STM32** | `My/` (이 저장소 본체) | 패킷 파싱 → 안전 FSM 판정 → 릴레이/서보/LED/부저 구동 → 텔레메트리 회신 |

### 왜 이렇게 3단으로 나눴나

- **판정(Jetson)과 차단(STM32)을 물리적으로 분리한다.** Linux 는 실시간 보장이 없고 부팅/스왑/GC 로 수백 ms 씩 멈출 수 있다. 부하를 끊는 주체는 결정론적으로 도는 베어메탈 MCU 여야 한다.
- **Pi 는 중계와 로깅만 한다.** 판정 로직을 여기에 두지 않는다 — 중계 노드가 죽으면 STM32 는 통신 두절로 스스로 차단한다(`COMM_TRIP`). 판정이 Pi 에 있으면 Pi 가 죽었을 때 아무도 차단하지 않는다.
- **무선 구간(HC-06)만 CRC 바이너리다.** Jetson→Pi 는 유선 TCP 라 무결성이 보장되므로 사람이 읽을 수 있는 텍스트로 두고, 깨질 수 있는 Pi→STM32 구간만 CRC16 로 보호한다.

---

## 2. 데이터 흐름 (한 프레임이 흘러가는 경로)

```
[Jetson]  추론 1프레임
   │  state / area / spread / zone 계산
   ▼
   "1 500 -30 1\n"                             ← TCP, 공백 구분 정수 4개 + 개행
   │
[Pi] server.c  select() 루프
   │  ① sscanf("%d %d %d %d") 로 파싱
   │  ② SEQ 부여 (0~255 순환)
   │  ③ build_packet() → 12바이트 + CRC16
   ▼
   55 AA 07 2A 01 F4 01 E2 FF 01 55 33          ← /dev/rfcomm0 (HC-06)
   │
[STM32] uart.c ISR → 링버퍼 push (파싱 안 함)
   │
   packetUpdate()   ← 슈퍼루프 **매 회전** 호출
   │  STX/LEN 확인 → 12B 조립 → CRC 검증 → s_last 갱신 + s_last_ms = millis()
   ▼
   safetyFsmUpdate()  ← **100ms 슬롯**
   │  ① 통신 경과시간(age) 계산
   │  ② 비전 판정 (fsmEvalVision)
   │  ③ 히스테리시스 (fsmDebounce)
   │  ④ 우선순위 결정 → fsmEnter(next)
   │       차단(릴레이/서보) → 표시(LED/부저) → 로그 순서
   ▼
   packetSendTelemetry()  ← 출력 처리가 **끝난 뒤** 마지막에
   │
   A5 5A 03 2A 04 01 xx xx                      ← SEQ 에코 + FSM + FLAGS
   │
[Pi] feed_telemetry() → CRC 검증 후 로그 + leak_event 기록
   "<- fsm = DANGER    , latched = 1 , comm_ok = 1"
```

핵심 타이밍 성질 세 가지:

1. **`packetUpdate()` 는 슬롯에 묶지 않는다.** 100ms 슬롯에 넣으면 수신 인식이 최대 100ms 늦어지고 그만큼 차단이 늦다. 파서는 링버퍼를 비우는 것뿐이라 싸다.
2. **판정은 100ms 주기다.** 최악의 차단 지연 = 영상 프레임 지연 + 링크 지연 + 100ms(슬롯) 이다.
3. **텔레메트리는 항상 마지막이다.** `uartWrite` 가 blocking 이지만 8바이트(약 0.7ms @115200)이고, 릴레이 차단은 이미 `fsmEnter()` 안에서 끝난 뒤라 판정 지연에 영향이 없다.

---

## 3. 폴더 구조

```
AI_mini_project/
├── My/                       ← 직접 작성한 애플리케이션 코드 (이 문서의 주 대상)
│   ├── ap/
│   │   ├── ap.h/.c           apInit(), apMain() : 슈퍼루프 + 10ms/100ms 스케줄러
│   │   │                     (+ Day1 셀프테스트, AP_USE_SELFTEST 로 전환)
│   │   ├── packet.h/.c       링크 프로토콜 : 12B 명령 파서 + 8B 텔레메트리 + CRC16
│   │   └── safety_fsm.h/.c   안전 상태 머신 : 판정 → 릴레이/서보/LED/부저
│   ├── common/
│   │   └── def.h             표준 라이브러리 헤더만
│   └── hw/
│       ├── hw_def.h          핀맵 + 채널 정의 + CubeMX 생성 헤더 (유일한 보드 설정 파일)
│       ├── hw.h              드라이버 헤더 집합
│       ├── hw.c              hwInit(), millis()
│       └── driver/
│           ├── led.h/.c      상태 LED 3(녹·황·적) + 하트비트(LD2)
│           ├── relay.h/.c    릴레이 2채널 (de-energize to trip)
│           ├── buzzer.h/.c   경보 부저 (TIM3_CH1 PWM)
│           ├── servo.h/.c    SG90 밸브 (TIM2_CH1 PWM)
│           ├── button.h/.c   리셋 버튼 B1 폴링 디바운싱
│           └── uart.h/.c     2채널 링버퍼 UART
│
├── Core/, Drivers/           ← CubeMX 생성 (직접 수정 금지, USER CODE 가드 안에서만)
├── cmake/, CMakeLists.txt    ← 빌드 (My/ 소스 등록은 **루트** CMakeLists.txt)
├── AI_mini_project.ioc       ← CubeMX 프로젝트
└── raspberry_code/
    ├── server.c              ← Pi 중계 서버
    └── README_PI.md
```

---

## 4. 계층 구조와 헤더 포함 규칙

`My/` 는 **완전한 단방향 include 체인**입니다.

```
def.h        ← 아무것도 include 하지 않는다 (표준 라이브러리만)
hw_def.h     ← def.h + CubeMX 헤더(main/gpio/usart/tim) + 핀맵/채널 매크로
driver/*.h   ← hw_def.h 만
hw.h         ← hw_def.h + 모든 driver/*.h        (단일 통합 지점)
ap.h         ← hw.h
```

**왜 이 규칙이 필요한가.** 기존 구조는 `hw_def.h` 가 `uart.h` 를 include 하고 `uart.h` 가 다시 `hw_def.h` 를 include 하는 순환 구조였습니다. 인클루드 가드 덕에 컴파일 자체는 되지만, **어느 파일을 먼저 컴파일하느냐에 따라 선언이 안 보이는 경우**가 생깁니다. 위 규칙은 그 가능성을 구조적으로 없앱니다.

지켜야 할 두 가지:

- `def.h` 에 프로젝트 헤더를 **절대** 넣지 않는다.
- `hw_def.h` 에 드라이버 헤더(`led.h`, `uart.h` …)를 **절대** 넣지 않는다. 드라이버 헤더를 모으는 일은 `hw.h` 담당이다.

### 계층별 책임

| 계층 | 아는 것 | 모르는 것 |
| --- | --- | --- |
| `driver/` | 레지스터, HAL, 핀 | FSM 상태, 프로토콜, 스케줄 |
| `hw.c` | 드라이버 초기화 순서, 타임베이스 | 판정 로직 |
| `ap/packet.c` | 바이트 레이아웃, CRC | 릴레이·서보의 존재 |
| `ap/safety_fsm.c` | 판정 임계값, 출력 정책 | UART 하드웨어, 프레임 포맷 |
| `ap/ap.c` | 슬롯 주기 | 판정 내용 |

덕분에 **핀이 바뀌면 `hw_def.h` 만**, **임계값이 바뀌면 `safety_fsm.h` 만**, **프레임이 바뀌면 `packet.h/.c` 만** 고치면 됩니다.

---

## 5. 하드웨어 매핑 (`My/hw/hw_def.h`)

보드는 **NUCLEO-F411RE** (STM32F411RETx, Cortex-M4 @ 84 MHz)

| 기능 | 핀 / 페리페럴 | 비고 |
| --- | --- | --- |
| 상태 LED 녹 | PB12 | `HW_LED_CH_GREEN` |
| 상태 LED 황 | PB13 | `HW_LED_CH_YELLOW` |
| 상태 LED 적 | PB14 | `HW_LED_CH_RED` |
| 하트비트 LED | PA5 (온보드 LD2) | 포트가 달라 채널 배열에 섞지 않음 |
| 릴레이 — 세정펌프 | PC0 | `HW_RELAY_CH_PUMP` |
| 릴레이 — 도크전원 | PC1 | `HW_RELAY_CH_DOCK` |
| 부저 | PA6 (TIM3_CH1 PWM) | 듀티 50% ON/OFF |
| 서보(밸브) | PA0 (TIM2_CH1 PWM) | 20ms 주기, 1tick = 1us |
| 리셋 버튼 | PC13 (온보드 B1) | 풀업, 누르면 LOW. **10ms 폴링** |
| 디버그 UART | USART2 / PA2·PA3 (ST-Link VCP) | **115200** 8N1 |
| 링크 UART | USART1 / PA9·PA10 (HC-06) | `HW_UART_BAUD_LINK` = **9600** |

> **LED 3핀을 PB12~14 연속 비트에 둔 이유** — FSM 전환 시 BSRR **단일 write** 로 3핀을 원자적으로 갱신하기 위함입니다. 3번 나눠 쓰면 그 사이 인터럽트가 끼어들어 "황+적 동시 점등" 같은 순간적 모순 표시가 생깁니다.

> **링크 보드레이트 주의** — Pi 쪽 `./server ... 115200` 인자는 `/dev/rfcomm0` 에서 **무시됩니다**(블루투스 소켓이라 termios 보드레이트가 적용되지 않음). 실제 물리 속도를 결정하는 건 **HC-06 모듈 설정값**과 **`HW_UART_BAUD_LINK`** 둘뿐입니다. HC-06 을 `AT+BAUD8` 로 115200 에 맞췄다면 `hw_def.h` 도 115200 으로 바꿔야 합니다.

---

## 6. 실행 구조 — 슈퍼루프 스케줄러 (`My/ap/ap.c`)

```c
int main(void)          /* Core/Src/main.c */
{
  HAL_Init(); SystemClock_Config();
  MX_GPIO_Init(); MX_TIM2_Init(); MX_TIM3_Init();
  MX_USART2_UART_Init(); MX_USART1_UART_Init();

  /* USER CODE BEGIN 2 */
  apInit();
  apMain();             /* 리턴하지 않는다 */
  /* USER CODE END 2 */
}
```

### `apInit()`

```
hwInit()                    → 드라이버 초기화 (순서 자체가 안전 설계, 아래 참조)
uartPrintf(DEBUG, "boot")   → 부팅 배너
safetyFsmInit()             → FSM 을 INIT 으로 진입 (= 전부 차단). packetInit() 포함
buzzerSetMode(BUZZER_SHORT) → 부팅 완료 비프 1회
```

`hwInit()` 의 초기화 순서:

```c
relayInit();   /* ← 반드시 첫 번째. 다른 무엇이 전원을 켜기 전에 부하를 차단 */
ledInit();
buttonInit(); servoInit(); buzzerInit(); uartInit();
```

아래에서 **어떤 초기화가 실패하더라도 부하는 이미 차단 상태**입니다.

### `apMain()` — 협력형 슈퍼루프

```c
while (1) {
    now = millis();

    packetUpdate();                         /* 매 루프 — 수신 지연 최소화 */

    if ((now - pre_10ms) >= 10) {  ... }    /* 10ms  슬롯 */
    if ((now - pre_100ms) >= 100) { ... }   /* 100ms 슬롯 */
}
```

| 슬롯 | 하는 일 | 왜 이 주기인가 |
| --- | --- | --- |
| **매 루프** | `packetUpdate()` | 수신 인식 지연 = 곧 차단 지연 |
| **10 ms** | `buttonUpdate()` / `ledUpdate(now)` / `buzzerUpdate()` | 사람이 인지하는 속도. 버튼 디바운스 단위 |
| **100 ms** | `safetyFsmUpdate()` (판정 → 출력 → 텔레메트리), 200ms 마다 하트비트 토글 | 영상 프레임 주기와 맞춘 안전 판정 주기 |

> **타이밍 컨벤션 (필수)** — 항상 `(now - prev) >= SLOT` 형태로 비교하고 `now >= prev + SLOT` 는 쓰지 않습니다. unsigned 뺄셈은 약 49.7일마다 오는 `millis()` 오버플로우 구간에서도 경과시간이 정확하지만, 덧셈 형태는 그 시점에 한 번 깨집니다.

`packetUpdate()` 에는 호출당 **64바이트 파싱 예산**(`PKT_PARSE_BUDGET`)이 있습니다. 링버퍼(256B)가 가득 찬 채로 들어와도 메인 루프가 한 번에 오래 잡히지 않게 하고, 남은 바이트는 다음 회전에서 이어 처리합니다.

---

## 7. 링크 프로토콜 (`My/ap/packet.c` ↔ `raspberry_code/server.c`)

두 파일의 레이아웃은 **바이트 단위로 일치**해야 합니다. 한쪽만 고치면 CRC 가 통과하지 못하고 링크가 **조용히** 죽습니다.

### 7.1 Jetson → Pi (TCP, 텍스트)

```
"<state> <area> <spread> <zone>\n"
```

| 필드 | 타입 | 의미 |
| --- | --- | --- |
| `state` | int | Jetson 판정 단계 — `0` NORMAL / `1` SMALL_LEAK / `2` WARNING / `3` DANGER / `4` SENSOR_ERR(예약) |
| `area` | int16 | 누출 면적, **0.01% 단위** (`500` = 5.00%). 기준은 Monitoring ROI |
| `spread` | int16 | 확산 확정 플래그 `0`/`1` (Jetson analyzer 의 `spreading`) |
| `zone` | int | 충전 단자 침범 `0`/`1` |

- `state` 값의 원본은 Jetson `leakguard/tcp_client.py` 의 `LEVEL_TO_STATE` 이고, STM32 `My/ap/packet.h` 의 `PKT_STATE_*` 가 같은 값을 씁니다. **두 곳을 함께 고쳐야 합니다.**
- 공백으로 구분된 정수 4개 + `\n`. `sscanf("%d %d %d %d")` 로 파싱하며, **4개가 다 안 맞으면 그 줄은 조용히 버려집니다.**
- `state` 가 `0~4` 밖이면 그 줄은 버리고 Pi 콘솔에 경고를 찍습니다. `area` 는 `0~32767` 로 자르고(STM32 에서 int16 로 읽히므로), `spread`/`zone` 은 0/1 로 정규화한 뒤 패킷에 실립니다.
- 한 줄이 128자를 넘으면 줄 버퍼가 리셋됩니다.
- SEQ 는 Jetson 이 아니라 **Pi 가 붙입니다**(0~255 순환).
- Jetson 쪽 Python 전송 코드는 이 저장소에 없습니다. 위 4개 필드 형식만 지키면 언어·구현은 무관합니다.

### 7.2 Pi → STM32 (12바이트, Little-endian)

```
 off  0-1   STX     0x55 0xAA
 off  2     LEN     7              (STX/CRC 를 뺀 페이로드 길이)
 off  3     SEQ     0~255 순환     (텔레메트리로 되돌아옴 — 수신 확인용)
 off  4     STATE   0 NORMAL / 1 SMALL_LEAK / 2 WARNING / 3 DANGER / 4 SENSOR_ERR
 off  5-6   AREA    int16, 0.01% 단위
 off  7-8   SPREAD  int16, 확산 확정 플래그 0/1
 off  9     ZONE    0 / 1
 off 10-11  CRC16   off 2~9 (8바이트) 대상, CRC16-CCITT-FALSE, LE
```

**검증 벡터** — `state=1, area=500, spread=-30, zone=1, seq=42`
→ `55 AA 07 2A 01 F4 01 E2 FF 01 55 33` (양측 구현 확인 완료)

이 벡터는 CRC·바이트 정렬 시험용입니다. `spread=-30` 은 현재 프로토콜에서 나오지 않는 값이지만, 음수 int16 인코딩을 함께 확인할 수 있어 그대로 둡니다.

CRC 는 CRC16-CCITT-FALSE (poly `0x1021`, init `0xFFFF`, no reflect, no final xor). 테이블(512B) 대신 비트 연산으로 계산합니다 — 12바이트 = 96회 루프이고 84MHz 에서 수 us 수준이라 테이블을 둘 이유가 없습니다.

### 7.3 STM32 → Pi (8바이트 텔레메트리)

```
 off  0-1   STX     0xA5 0x5A
 off  2     LEN     3
 off  3     SEQ     마지막으로 수신한 명령의 SEQ 를 그대로 에코
 off  4     FSM     fsm_state_t 현재 상태 (0~6)
 off  5     FLAGS   bit0 = latched, bit1 = comm_ok
 off  6-7   CRC16   off 2~5 (4바이트) 대상, LE
```

**SEQ 를 에코하는 이유**: Pi 가 "STM32 가 어디까지 받았는지"를 알 수 있습니다. 에코된 SEQ 가 Pi 가 보낸 SEQ 를 따라오지 않으면 Pi → STM32 방향이 막힌 것입니다.

`FSM` 값의 열거 순서는 host 의 `fsm_name[]` 과 **반드시 일치**해야 합니다:
`{ INIT, NORMAL, CAUTION, LEAK, DANGER, COMM_WARN, COMM_TRIP }`

### 7.4 수신 파서의 재동기화 정책

무선 구간이라 바이트가 유실·삽입될 수 있습니다. `packetResync()` 는 깨진 바이트가 **그 자체로 새 STX0(0x55)** 일 수 있다는 점을 반영합니다 — 무조건 `idx=0` 으로 되돌리면 그 프레임을 통째로 놓칩니다.

- LEN 필드(`7`)에서 한 번 더 거르므로 위장 헤더가 통과할 확률이 크게 줄어듭니다.
- 최악의 경우(페이로드 안에 `55 AA 07` 이 우연히 들어와 위장 헤더가 되는 경우)에도 그 12바이트를 소비하면서 CRC 로 걸러지고, 바로 다음 프레임에서 정렬이 복구됩니다. **손실은 최대 1프레임(100ms)** 으로, `COMM_WARN` 임계(500ms) 안에 충분히 들어옵니다.

> **`s_last_ms` 는 CRC 를 통과한 프레임에서만 갱신합니다.** 깨진 바이트로 타임아웃이 리셋되면 "쓰레기 수신 = 통신 정상" 이 되어버립니다.

---

## 8. 안전 상태 머신 (`My/ap/safety_fsm.c`)

### 8.1 상태와 출력

| 상태 | 조건 | 펌프 릴레이 | 도크 릴레이 | 서보(와이퍼) | LED | 부저 | 래치 |
| --- | --- | --- | --- | --- | --- | --- | --- |
| `INIT` | 첫 유효 패킷 이전 | 차단 | 차단 | PARK | 녹·황·적 동시 점멸 | OFF | — |
| `NORMAL` | 정상 | **통전** | **통전** | PARK | 녹 상시 | OFF | — |
| `CAUTION` | 미량 누출 | **통전** | **통전** | PARK | 황 상시 | 짧게 1회 | — |
| `LEAK` | 누출 확정 | **차단** | 통전 유지 | **5초 유지 시 1왕복 1회** | 황 점멸 | 느린 비프 | — |
| `DANGER` | 단자 침범 / 대량 누출 | **차단** | **차단** | PARK | 적 빠른 점멸 | 빠른 비프 | **5초 유지 시 O** |
| `COMM_WARN` | 통신 500ms 두절 | **차단** | 통전 유지 | PARK | 황↔적 교대 | 느린 비프 | — |
| `COMM_TRIP` | 통신 1500ms 두절 | **차단** | **차단** | PARK | 적 빠른 점멸 | 빠른 비프 | **O** (즉시) |

`LEAK`/`COMM_WARN` 에서 **도크 전원을 유지하는 이유**: 감시 없이 세정을 계속하지 않는다는 뜻일 뿐, 차량 도크 자체를 끊을 단계는 아닙니다. 도크까지 끊는 것은 `DANGER`/`COMM_TRIP` 입니다.

**와이퍼를 `LEAK` 에서만 돌리는 이유**: `CAUTION` 은 펌프가 아직 통전 상태라 뿌리면서 닦는 모순이 되고, 임계값(0.30%)이 낮아 닦아서 면적이 줄면 바로 `NORMAL` 로 내려갔다 다시 올라오며 와이퍼가 채터링합니다. `COMM_WARN`/`COMM_TRIP` 은 "지금 못 보고 있다"는 뜻이라 어디를 닦는지 확인할 수 없고, `DANGER` 는 대량 누출이라 문질러 퍼뜨리면 안 됩니다. 서보는 **안전 액추에이터가 아닙니다** — 세정액 차단은 펌프 릴레이가 전담하며 그쪽은 de-energize-to-trip 이라 MCU 가 멈춰도 끊긴 채로 남습니다.

**와이퍼를 `LEAK` 진입 즉시 돌리지 않는 이유**: 추론 결과는 `LEAK` 과 `CAUTION` 사이를 오갈 수 있어서, 진입 즉시 돌리면 경계에서 깜빡일 때마다 와이퍼가 기동해 SG90 이 계속 돌아갑니다. `LEAK` 이 `FSM_WIPE_CONFIRM`(50프레임 = 5초) **연속 유지**될 때 `safetyFsmUpdate()` 가 `servoSetMode(SERVO_MODE_WIPE)` 를 **한 번만** 부르고, 서보는 0° → 150° → 0° 를 `HW_SERVO_WIPE_MAX_CYCLES`(1)왕복(약 2초) 한 뒤 스스로 PARK 에 멈춥니다. `DANGER` 의 차단/래치 분리와 같은 구조이며, 펌프 차단은 이 지연과 무관하게 `LEAK` 진입 즉시 그대로 합니다 — 늦추는 것은 청소일 뿐 안전 동작이 아닙니다.

**다시 닦는 조건은 "완화됐다가 다시 올라올 때" 뿐입니다**: `s_leak_cnt`/`s_wiped` 를 지우는 것은 `NORMAL`/`CAUTION` 으로 내려갔을 때뿐이고, `DANGER`·`COMM_WARN`·`COMM_TRIP` 은 카운터를 **그대로 얼려 둡니다**. 손이 스쳐 `LEAK → DANGER → LEAK` 로 되돌아오는 것은 새 누출이 아니라 같은 누출이라, 지우면 오검출로 `DANGER` 를 한 번 찍고 내려올 때마다 이미 닦은 자리를 또 닦게 됩니다. 통신 경고/두절도 "못 보고 있었을 뿐" 이라 회복만으로 새 사건이 되지는 않습니다(`COMM_TRIP` 래치는 해제 조건상 `area < FSM_AREA_LEAK` 를 요구하므로 풀리면 `NORMAL`/`CAUTION` 을 거쳐 자연히 리셋됩니다).

`DANGER` 의 **차단은 즉시, 래치만 5초**입니다 — 자세한 것은 §8.4.1.

### 8.2 판정 우선순위

```
통신 두절(COMM_TRIP)  >  래치 유지  >  통신 경고(COMM_WARN)  >  비전 판정
```

래치가 통신 경고보다 위에 있는 이유: 이미 위험으로 확정돼 사람이 확인해야 하는 상태를, 통신 상태 변화가 덮어써서는 안 됩니다.

`INIT` 에서 통신 없음을 **COMM_TRIP 으로 래치하지 않는 이유**: `INIT` 자체가 이미 전부 차단된 안전 상태이고, "Pi 를 늦게 켰다" 는 이유로 버튼을 눌러야 풀리는 래치를 걸면 브링업이 매번 막힙니다.

### 8.3 비전 판정 임계값 (`safety_fsm.h`)

`area` 는 0.01% 단위이고 기준 면적은 Monitoring ROI 입니다. **판정 코드에는 상수를 직접 쓰지 않고 전부 이 헤더의 매크로만 씁니다.**

임계값은 Jetson 의 `config.yaml` → `analysis` 절과 **같은 값으로 맞춰져 있습니다**. Jetson 화면이 DANGER 면 STM32 도 DANGER 여야 하기 때문이며, 한쪽만 바꾸면 두 장치가 다른 단계를 표시합니다.

| 매크로 | 값 | 의미 | Jetson `config.yaml` |
| --- | --- | --- | --- |
| `FSM_AREA_CAUTION` | 30 | 0.30% 이상 → 주의 | `leak_detect_ratio: 0.3` |
| `FSM_AREA_LEAK` | 150 | 1.50% 이상 → 누출 확정 | `warning_ratio: 1.5` |
| `FSM_AREA_DANGER` | 350 | 3.50% 이상 → 위험 | `danger_ratio: 3.5` |
| `FSM_SPREAD_ESCALATE` | 1 | 확산 확정 시 한 단계 승격 | `spreading_escalates: true` |
| `FSM_SENSOR_ERR_LEAK_CNT` | 30 | 3초 연속 센서오류 → 누출 취급 | — |
| `FSM_COMM_WARN_MS` | 500 | 5프레임 유실 → 경고 | — |
| `FSM_COMM_TRIP_MS` | 1500 | 15프레임 유실 → 차단 + 래치 | — |

단계 대응은 이름만 다르고 의미는 같습니다:

| Jetson `LEVELS` | `state` | STM32 `vision_level_t` | FSM 상태 |
| --- | --- | --- | --- |
| `NORMAL` | 0 | `LV_NORMAL` | `FSM_NORMAL` |
| `SMALL_LEAK` | 1 | `LV_CAUTION` | `FSM_CAUTION` |
| `WARNING` | 2 | `LV_LEAK` | `FSM_LEAK` |
| `DANGER` | 3 | `LV_DANGER` | `FSM_DANGER` |

판정 순서(`fsmEvalVision`):

1. **센서오류(`state == PKT_STATE_SENSOR_ERR`, 4)** → 짧으면 `CAUTION`, 3초 이상 지속되면 `LEAK`.
   "누출 없음"이 아니라 **"알 수 없음"** 이므로 정상으로 되돌리지 않습니다. 길어지면 감시 불능이므로 누출과 동급으로 올립니다. (현재 Jetson 은 이 값을 보내지 않습니다 — 예약된 경로입니다.)
2. **두 경로를 계산해 높은 쪽**을 택합니다.
   - `fsmLevelFromState()` — Jetson 이 이미 내린 판정(`state`)을 그대로 따릅니다. 이것 때문에 Jetson 이 DANGER 면 STM32 도 반드시 DANGER 가 됩니다.
   - `fsmLevelFromArea()` — 같은 임계값으로 STM32 가 `area` 를 직접 다시 판정하고, `spread != 0` 이면 한 단계 승격합니다(`CAUTION→LEAK`, `LEAK→DANGER` — Jetson 의 `spreading_escalates` 와 같은 규칙). Jetson 판정 로직이 바뀌거나 `state` 만 오염돼도 숫자만 보고 차단할 수 있는 **독립 경로**입니다.

   임계값이 같으므로 평상시 두 값은 일치하고, 어긋날 때만 안전한 쪽으로 붙습니다.
3. **`zone != 0`** → 위 결과와 무관하게 `DANGER`. 충전 단자 침범은 면적과 무관하게 즉시 위험이며, STM32 가 혼자서도 확인할 수 있는 사실이라 마지막에 한 번 더 못을 박습니다.

### 8.4 히스테리시스 — 비대칭인 이유

| 방향 | 필요 연속 프레임 | 시간 |
| --- | --- | --- |
| 승격 (`FSM_CONFIRM_UP`) | 1 | 즉시 |
| `DANGER` 승격 = **차단** (`FSM_CONFIRM_DANGER`) | 1 | 즉시 |
| `DANGER` **래치** (`FSM_LATCH_CONFIRM`) | 50 | 5s |
| 완화 (`FSM_CONFIRM_DOWN`) | 3 | 300ms |

**잘못 올리면 잠깐 멈추는 것으로 끝나지만, 잘못 내리면 누출 중에 펌프가 다시 돕니다.** 후보 단계가 바뀌면 카운트는 재시작합니다.

**승격을 즉시로 둔 이유**: Jetson 이 이미 한 번 걸러낸 값을 보냅니다(`config.yaml` 의 `ema_alpha` 0.25, `detection_window_frames` 3 / `detection_required_frames` 2, 확산은 `spreading_confirm_frames` 5). STM32 에서 또 2프레임을 요구하면 **이중 디바운스**가 되어 STM32 표시가 Jetson 화면보다 늘 한 박자 늦습니다.

**완화만 3프레임을 남긴 이유**: 면적이 임계값 경계(예 1.49% ↔ 1.51%)를 오갈 때 완화까지 즉시로 두면 릴레이가 100ms 단위로 붙었다 떨어졌다 하며 코일과 펌프 모터를 갉아먹습니다. 300ms 는 그 채터링만 막고 Jetson 과의 표시 차이는 사실상 없앤 값입니다.

비전 판정 단계(`vision_level_t`)를 FSM 상태와 **분리**해 둔 이유: 통신 상태(WARN/TRIP)가 비전 판정을 덮어쓰기 때문에, 두 축을 한 변수에 섞으면 히스테리시스가 꼬입니다.

#### 8.4.1 `DANGER` 는 차단과 래치가 분리되어 있습니다

| | 담당 | 시점 |
| --- | --- | --- |
| 릴레이 차단 (`relayCutAll`) | `fsmEnter()` | **DANGER 진입 즉시** |
| 래치 (`s_latched = true`) | `safetyFsmUpdate()` | **DANGER 가 `FSM_LATCH_CONFIRM`(50프레임 = 5초) 연속 유지될 때** |

**왜 나눴는가**: 웹캠 앞으로 손이 스치기만 해도 Jetson 이 `danger_overlap`(단 1프레임, 20픽셀)으로 즉시 `DANGER` 를 올립니다. 진입 즉시 래치하면 그때마다 사람이 보드까지 가서 B1 을 눌러야 하고, 그게 반복되면 결국 래치를 꺼두게 됩니다 — 그러면 진짜 사고에도 안 걸립니다.

차단은 그대로 즉시 하므로 **안전 여유는 조금도 줄지 않습니다.** 스친 손은 0.2초 차단됐다가 스스로 복귀하고(완화 300ms), 진짜 위험만 5초 뒤 래치되어 사람 확인을 요구합니다. 래치되는 순간 디버그 UART 에 찍힙니다:

```
[FSM] DANGER held 50 frames -> latched
```

`COMM_TRIP` 은 여기서 세지 않고 진입 즉시 래치합니다 — `FSM_COMM_TRIP_MS`(1.5초) 두절을 이미 확인한 뒤에 들어오는 상태라 그 자체가 시간 확정된 판정이고, 여기에 5초를 또 얹을 이유가 없습니다.

연속을 요구하므로 `DANGER` 와 `LEAK` 을 오가며 깜빡이면 래치는 걸리지 않습니다. 그래도 도크 릴레이는 `CAUTION`/`NORMAL` 로 완화되기 전까지 끊긴 채로 있습니다(`fsmEnter()` 에서 `DANGER`/`LEAK` 어느 쪽도 도크를 다시 붙이지 않습니다).

**이 억제를 Pi 에 두면 안 됩니다.** `server.c` 에서 값을 붙잡아 두는 방식은 ① Pi 가 재시작하면 필터가 통째로 사라지고, ② 붙잡는 동안 STM32 에 낡은 `area` 가 가서 §8.3 의 독립 면적 경로(`fsmLevelFromArea`)까지 눈이 멀며, ③ *판정은 Jetson, 차단은 STM32, Pi 는 중계만* 이라는 역할 분리를 깹니다.

### 8.5 래치 해제 조건 — B1 만으로는 안 됩니다

`DANGER` / `COMM_TRIP` 에 걸린 래치는 리셋 버튼(B1)을 눌러도 **원인이 살아있으면 풀리지 않습니다**(`fsmResetAllowed()`).

```
통신 회복      age < FSM_COMM_WARN_MS (500ms)
센서 정상      state != PKT_STATE_SENSOR_ERR
단자 정상      zone == 0
면적 정상      area < FSM_AREA_LEAK (150)
판정 정상      Jetson state 가 WARNING/DANGER 가 아님
```

다섯 조건이 **모두** 만족해야 해제됩니다. 거부되면 디버그 UART 로 사유를 출력합니다:

```
[FSM] reset rejected (area=520 zone=1 age=120)
```

원인이 살아있는 상태에서 풀어주는 것은 안전 장치가 아닙니다.

### 8.6 상태 진입 동작 순서 (`fsmEnter`)

진입 동작은 **전이 시 1회만** 실행되며, 순서가 고정되어 있습니다.

```
① 차단   relayCutAll() / relayCut() / servoGotoSafe()   ← 항상 먼저
② 표시   ledSetPattern() / buzzerSetMode()              ← 다음
③ 로그   uartPrintf(DEBUG, ...)  (blocking)             ← 가장 마지막
```

blocking UART 로그가 차단보다 앞서면, 그 3ms 동안 릴레이가 붙어 있게 됩니다.

`relayCutAll()` 은 두 채널을 **BSRR 단일 write** 로 동시에 떨어뜨립니다 — 시간차 차단으로 "도크 전원만 살아있는" 위험 구간을 만들지 않기 위함입니다.

---

## 9. 드라이버 계층 설계 노트 (`My/hw/driver/`)

포트/핀이 아니라 **논리적 채널 인덱스**로 다룹니다: `relayEnable(HW_RELAY_CH_PUMP)`, `uartPrintf(HW_UART_CH_DEBUG, ...)`.

### relay.c — de-energize to trip

부하는 반드시 **NO(Normally Open)** 접점에 배선합니다. 코일이 여자될 때만 통전되므로 **MCU 정지·전원 상실·배선 단선 시 자동으로 차단**됩니다. 소프트웨어가 죽어도 안전측으로 떨어지는 것이 이 설계의 핵심입니다.

> **`HW_RELAY_ACTIVE_LOW`(현재 `1`)는 릴레이 모듈 실물과 반드시 일치해야 합니다.** 값이 틀리면 "차단"이 곧 "통전"이 되어 페일세이프 설계가 정반대로 뒤집힙니다.

### led.c — 상태 없는 점멸

점멸 위상을 `now_ms` 만으로 계산하므로 드라이버가 내부 타이머 상태를 갖지 않습니다.

```c
uint8_t fast = (now_ms % 300) < 150;   /* ~3.3Hz 빠른 점멸 */
uint8_t alt  = (now_ms % 800) < 400;   /* 황↔적 교대 위상  */
```

FSM 은 상태 진입 시 `ledSetPattern()` 을 1회 부를 뿐이고, 실제 깜빡임은 10ms 슬롯의 `ledUpdate(now)` 가 만듭니다. **표시 타이밍과 상태 판정의 분리**가 이 프로젝트 전반의 원칙입니다(부저도 동일).

3핀 갱신은 BSRR 단일 write:

```c
HW_LED_PORT->BSRR = set | (clr << 16);   /* 하위16 = Set, 상위16 = Reset */
```

### uart.c — 링버퍼 + ISR 최소화

- `HW_UART_RX_BUF_LEN`(256)은 **반드시 2의 거듭제곱**입니다. 마스크(`& (LEN-1)`)로 wrap 하며 `%` 를 쓰지 않습니다 — Cortex-M4 에서 나눗셈은 수십 사이클입니다.
- `rx_head`/`rx_tail` 은 **`volatile`** 입니다. 없으면 `-O2` 에서 컴파일러가 head 를 레지스터에 캐싱해 메인 루프가 영원히 갱신을 못 봅니다(실제로 발생).
- **RX ISR 콜백은 바이트 push 와 `HAL_UART_Receive_IT` 재무장만 합니다. ISR 안에서 절대 파싱하지 않습니다.**
- **`HAL_UART_ErrorCallback` 의 재무장은 필수입니다.** 오버런(ORE)이 한 번만 발생해도 HAL 은 수신 상태를 READY 로 되돌리고 멈춰버립니다 — 재무장하지 않으면 그 순간부터 바이트가 하나도 안 들어옵니다. 무선 링크에서 특히 자주 밟습니다.
- `uartWrite`/`uartPrintf` 는 **블로킹**입니다(115200bps 에서 40바이트 ≈ 3.5ms). **안전/FSM 판정 경로에서 호출하지 마세요.**

### button.c — EXTI 가 아니라 10ms 폴링

기계식 접점은 한 번 누를 때 수십 번 채터링합니다. EXTI 로 받으면 그 채터링이 그대로 인터럽트 폭주가 되어 메인 루프의 실시간성을 깎습니다. **10ms × 3 = 30ms 안정화 폴링**이 안전 시스템에서는 훨씬 예측 가능합니다.

`buttonGetPressed()` 는 **읽으면 플래그가 지워지는 1회 소비형**입니다. FSM 과 Day1 셀프테스트를 동시에 켤 수 없는 이유가 이것입니다 — 서로 버튼을 소비합니다.

### servo.c — 코드에서 ARR 을 확정

TIM2 는 32비트 타이머라 CubeMX 기본 ARR(`0xFFFFFFFF`)이 남으면 PWM 주기가 20ms 가 아니라 **약 71분**이 되어 SG90 이 신호를 전혀 인식하지 못합니다. `servoInit()` 이 `__HAL_TIM_SET_AUTORELOAD(&htim2, 19999)` 로 못을 박습니다.

`PSC=83` → 1tick = 1us 이므로 **CCR 값이 곧 펄스폭(us)** 입니다. float 없이 정수 연산만 씁니다. 각도는 `HW_SERVO_ANGLE_MAX` 로 clamping 해 기구부 파손을 막습니다.

펄스를 먼저 안전측(닫힘)으로 실어둔 뒤 PWM 출력을 켭니다 — 순서가 바뀌면 첫 주기에 이전 CCR 값으로 한 번 튈 수 있습니다.

---

## 10. 빌드

툴체인: **CMake + Ninja + `arm-none-eabi-gcc`** (툴체인 파일 `cmake/gcc-arm-none-eabi.cmake`)

```powershell
cmake --preset Debug          # 구성 (Release 프리셋도 동일)
cmake --build build/Debug     # build/Debug/AI_mini_project.elf + .map
```

- `.vscode/settings.json` 은 CMake 실행 파일로 `cube-cmake`(STM32CubeIDE 번들)를 쓰도록 되어 있습니다. 셸에서 직접 빌드할 때는 STM32CubeCLT 의 CMake/Ninja/`arm-none-eabi-gcc` 가 PATH 에 있어야 합니다.
- **`My/` 소스 등록은 루트 `CMakeLists.txt`** 의 `target_sources` / `target_include_directories` 에 합니다. `cmake/stm32cubemx/CMakeLists.txt` 는 CubeMX 재생성 시 덮어써지므로 거기에 넣으면 안 됩니다.

**현재 상태**: 빌드 통과. `-Wall -Wextra -Wshadow -Wconversion -Wsign-conversion` 에서 `My/` 소스 경고 0건. Debug 기준 FLASH 약 23KB / RAM 약 2.9KB.

Pi 쪽:

```bash
gcc -Wall -O2 -o server server.c
```

### CubeMX 생성 코드 수정 시 주의

`Core/`, `Drivers/`, `startup_stm32f411xe.s`, `.ld`, `cmake/stm32cubemx/` 는 `AI_mini_project.ioc` 로부터 **재생성**됩니다. 수동 편집은 반드시 `/* USER CODE BEGIN */ ... /* USER CODE END */` 가드 안에서만 하세요. 페리페럴/핀/클럭/타이머 파라미터 변경은 **CubeMX 에서 하고 재생성**해야 합니다.

`servoInit()` 이 TIM2 ARR 을 코드에서 다시 쓰는 것은 이 원칙의 예외가 아니라 보완입니다 — `.ioc` 값이 무엇이든 서보 주기가 20ms 로 확정되도록 드라이버가 못을 박는 것이고, 편집 대상은 `Core/` 가 아니라 `My/` 입니다.

---

## 11. 실행 절차

### 11.1 STM32 플래싱

STM32CubeProgrammer / ST-Link 로 `build/Debug/AI_mini_project.elf` 를 씁니다.
디버그 UART 는 USART2(ST-Link VCP), **115200 8N1**.

### 11.2 Pi — HC-06 바인딩 후 server 실행

```bash
# 최초 1회: 페어링 (bluetoothctl, PIN 1234) 후 trust
sudo rfcomm bind 0 <HC-06_MAC> 1

./server 5000 /dev/rfcomm0 115200
#         │    │            └ /dev/rfcomm0 에서는 무시됨 (§5 주의 참조)
#         │    └ 시리얼 장치 (USB-TTL 유선이면 /dev/ttyUSB0 등)
#         └ Jetson 이 접속할 TCP 포트

./server 5000 /dev/rfcomm0 115200 --dump   # 원시 수신 바이트 출력 (진단용)
```

### 11.3 Jetson — Python 전송 스크립트

Pi 의 IP:5000 으로 TCP 접속해, 추론 프레임마다 다음 한 줄을 보냅니다.

```
"{state} {area} {spread} {zone}\n"
```

- 100ms 주기(초당 10회) 전송을 기준으로 FSM 임계값이 잡혀 있습니다. 이보다 느리면 `FSM_COMM_WARN_MS`(500ms) / `FSM_CONFIRM_*` 프레임 수를 함께 조정해야 합니다.
- `area` 는 0.01% 단위 정수입니다. 면적 비율 5% → `500`. `spread` 는 확산 확정 플래그 0/1 입니다.
- `state` 는 Jetson 이 이미 내린 판정 단계이며 STM32 가 그대로 따릅니다(§8.3). 판정 임계값을 바꾸려면 Jetson `config.yaml` 과 `safety_fsm.h` 를 **같은 값으로** 함께 고쳐야 합니다.
- 소켓 write 후 flush 를 확인하세요(Nagle 은 Pi 쪽에서 `TCP_NODELAY` 로 꺼져 있지만 송신측도 버퍼링하지 않아야 100ms 주기가 유지됩니다).

### 11.4 정상 동작 확인

Pi 콘솔에 아래 두 줄이 100ms 주기로 번갈아 찍히면 전 구간 정상입니다.

```
-> STM32  seq= 42 state=3 DANGER     area=  500( 5.00%) spread=1 zone=1
<- fsm = DANGER    , latched = 1 , comm_ok = 1
```

두 줄의 `seq` 가 같이 올라가면 양방향 모두 정상입니다. `<-` 줄의 `seq` 가 뒤처지거나 멈춰 있으면 Pi → STM32 방향이, `<-` 줄 자체가 안 오면 STM32 → Pi 방향이 막힌 것입니다.

동시에 보드에서:

- 온보드 LD2(PA5)가 **200ms 주기로 끊김 없이** 깜빡임 → 메인 루프 생존
- 상태 LED 3색이 §8.1 표대로 표시
- 디버그 UART(115200)에 상태 전이 로그

```
[FSM] NORMAL -> LEAK (area=520 spread=40 zone=0)
```

---

## 12. 검증 절차

### 12.1 Day1 — 하드웨어 브링업 셀프테스트

`ap.c` 의 `AP_USE_SELFTEST` 를 `1` 로 바꾸고 빌드합니다(기본값 `0` = FSM 동작).
**FSM 과 동시에 켤 수 없습니다** — 리셋 버튼(B1)을 서로 소비하기 때문입니다.

온보드 파란 버튼(B1)을 누를 때마다 다음 단계로 넘어가고, 디버그 UART 로 단계 이름이 출력됩니다. 단계 전환 시 항상 `relayCutAll()` / `servoGotoSafe()` / 부저 OFF 로 안전측에 놓고 넘어갑니다.

| # | 단계 | 확인 |
| --- | --- | --- |
| 0 | LED GREEN | 녹 상시 |
| 1 | LED YELLOW | 황 상시 |
| 2 | LED YELLOW BLINK | 황 점멸 |
| 3 | LED RED BLINK | 적 빠른 점멸 |
| 4 | BUZZER | 빠른 비프 |
| 5 | RELAY PUMP | 멀티미터로 접점 도통 확인 |
| 6 | RELAY DOCK | 동일 |
| 7 | SERVO SWEEP | 1초 간격 왕복 |
| 8 | DONE | 황↔적 교대 |

전 단계 통과 + LD2 가 끊김 없이 깜빡이면 Day1 DoD 달성입니다.

### 12.2 Day2 — 링크 + FSM

`AP_USE_SELFTEST` 를 `0` 으로 두고, Jetson 전송 스크립트(또는 임의의 TCP 송신 도구)로 아래 값을 순서대로 보냅니다.

| 보내는 값 (`state area spread zone`) | 기대 결과 |
| --- | --- |
| (연결 전) | LED 3색 동시 점멸(`INIT`), 릴레이 전부 차단 |
| `0 0 0 0` | 녹 상시(`NORMAL`), 펌프·도크 통전, 와이퍼 PARK |
| `1 50 0 0` | 0.2초 뒤 황 상시(`CAUTION`) — 0.50% ≥ `FSM_AREA_CAUTION`(30) |
| `2 200 0 0` | 0.2초 뒤 황 점멸(`LEAK`), 펌프 차단 — 2.00% ≥ `FSM_AREA_LEAK`(150). 와이퍼는 **아직 안 움직임** |
| ↑ 를 **5초 이상** 계속 | 5초째에 `[FSM] LEAK held 50 frames -> wipe x1`, 0°→150°→0° 1왕복(약 2초) 뒤 PARK 정지. 계속 보내도 **다시 닦지 않음** |
| ↑ 중간에 `3 400 0 0` 을 잠깐 끼우고 다시 `2 200 0 0` | `LEAK → DANGER → LEAK` 로 돌아와도 **와이퍼 안 움직임** — 완화(`NORMAL`/`CAUTION`)를 거치지 않으면 새 사건으로 세지 않음 |
| `3 400 0 0` | 즉시 적 빠른 점멸(`DANGER`), 전부 차단 — 4.00% ≥ `FSM_AREA_DANGER`(350). 아직 **래치 아님**(`latched=0`) |
| `1 50 0 1` | 즉시 `DANGER` — `zone` 은 면적과 무관하게 위험 |
| ↑ 를 **1초만** 보내다 `0 0 0 0` | 0.3초 뒤 `NORMAL` 복귀, 릴레이 재통전. **래치 안 걸림** — 손이 스친 경우의 기대 동작(§8.4.1) |
| ↑ 를 **5초 이상** 계속 | 5초째에 `[FSM] DANGER held 50 frames -> latched`, `latched=1` |
| 그 뒤 `0 0 0 0` | **`DANGER` 유지**(래치). B1 을 눌러야 `NORMAL` 복귀 |
| (전송 중단) | 0.5초 뒤 `COMM_WARN`, 1.5초 뒤 `COMM_TRIP` + **즉시** 래치 |
| `1 50 1 0` | `spread=1` 로 한 단계 승격 → `LEAK` (면적만 보면 CAUTION) |
| `4 0 0 0` 을 3초 이상 | `CAUTION` → `LEAK` (센서오류 지속) |
| `0 400 0 0` | `DANGER` — Jetson 이 NORMAL 이라 해도 면적 경로가 독립적으로 올립니다(§8.3의 max 규칙 확인용) |
| `3 0 0 0` | `DANGER` — 면적이 0 이어도 Jetson 판정을 그대로 따릅니다 |

래치 상태에서 원인을 남겨둔 채 B1 을 누르면 디버그 UART 에 `[FSM] reset rejected (...)` 가 찍혀야 합니다.

### 12.3 CRC 단위 확인

호스트에서 `crc16()`, 보드에서 `packetCrc16()` 에 §7.2 검증 벡터를 넣어 `0x3355` 가 나오는지 확인합니다. 링크가 조용히 죽었을 때 가장 먼저 볼 곳입니다.

---

## 13. 트러블슈팅

| 증상 | 원인 후보 | 확인 방법 |
| --- | --- | --- |
| Pi 에 `<-` 줄이 전혀 안 뜸 | STM32 TX(PA9) 미연결 / HC-06 미연결 | `./server ... --dump` 로 원시 바이트 확인 — 아무것도 안 보이면 배선 |
| `--dump` 에 무의미한 바이트가 쏟아짐 | **보드레이트 불일치** | HC-06 설정값과 `HW_UART_BAUD_LINK` 를 맞춤 (§5) |
| STM32 가 반응 없음, LD2 는 깜빡임 | 수신 CRC 실패 | `packetGetCrcErrCount()` 확인. 양쪽 `build_packet` 레이아웃 비교 |
| 한동안 되다가 수신이 영구히 멈춤 | UART 오버런(ORE) 후 재무장 실패 | `HAL_UART_ErrorCallback` 이 링크되어 있는지 확인 |
| **"차단"인데 부하가 살아있음** | `HW_RELAY_ACTIVE_LOW` 값이 모듈과 반대 | 릴레이 모듈 실물 확인 후 `hw_def.h` 수정 — **가장 위험한 오류** |
| 서보가 전혀 안 움직임 | TIM2 ARR 이 기본값 | `servoInit()` 이 호출되는지 확인 (`hwInit()` 안) |
| 시리얼 열기 실패 (`errno`) | rfcomm 바인딩 안 됨 / 페어링 안 됨 | `sudo rfcomm release 0` 후 다시 bind, `bluetoothctl` 에서 pair/trust |
| `[server] 시리얼 링크 끊김(EOF)` | RFCOMM 연결 해제 | `sudo rfcomm release 0` → 다시 bind → server 재실행 |
| LD2 가 멈춤 | 메인 루프 정지(HardFault 등) | 릴레이는 자동 차단됨(de-energize). 디버거 attach |

---

## 14. 남아있는 하드웨어 확인 사항

- **`HW_RELAY_ACTIVE_LOW`(현재 `1`) 와 릴레이 모듈 실물의 일치** — 틀리면 페일세이프가 정반대로 뒤집힙니다.
- ACTIVE_LOW 모듈을 쓸 경우, `MX_GPIO_Init()` 이 PC0/PC1 을 LOW(=여자)로 내린 뒤 `relayInit()` 이 HIGH 로 올릴 때까지 **수십 us 의 틈**이 있습니다. 코일 응답(수 ms)보다 훨씬 짧아 실제로 접점이 붙지는 않지만, CubeMX 에서 PC0/PC1 의 Output Level 을 **High** 로 지정해두면 이 틈 자체가 사라집니다.
- B1(PC13)은 `.ioc` 상 `GPIO_MODE_IT_FALLING` 이지만 NVIC 에서 `EXTI15_10_IRQn` 이 꺼져 있어 인터럽트는 발생하지 않습니다. **의도한 대로 10ms 폴링만 동작합니다.**
- `.ioc` 의 TIM2 Counter Period 는 아직 CubeMX 기본값(`0xFFFFFFFF`)입니다. `servoInit()` 이 코드에서 확정하므로 동작에는 문제없지만, `19999` 로 맞춰두면 더 깔끔합니다.

---

## 15. 확장 노트

### FreeRTOS 로 전환한다면

바꿔야 하는 파일은 **두 개뿐**입니다.

- `uart.c` : 링버퍼 → `osMessageQueue`
- `ap.c` : `apMain()` 의 슬롯 비교문 → `osDelay` 기반 태스크 분리

`driver/` 계층의 led / relay / servo / buzzer / button 은 **전혀 수정하지 않아도 됩니다.** 계층을 나눈 목적이 바로 이것입니다.

### 무엇을 바꿀 때 어디를 여는가

| 바꾸고 싶은 것 | 열 파일 |
| --- | --- |
| 핀 배치, 페리페럴 할당, 보드레이트 | `My/hw/hw_def.h` (+ 필요시 CubeMX 재생성) |
| 누출 판정 임계값, 히스테리시스, 통신 타임아웃 | `My/ap/safety_fsm.h` (매크로만) |
| 상태별 릴레이/서보/LED/부저 조합 | `My/ap/safety_fsm.c` 의 `fsmEnter()` |
| 프레임 레이아웃, CRC | `My/ap/packet.h/.c` **+ `raspberry_code/server.c` 동시에** |
| 슬롯 주기 | `My/ap/ap.c` 상단 `AP_SLOT_*` |
| LED 점멸 패턴 | `My/hw/driver/led.c` 의 `ledUpdate()` |
| Jetson 판정값 산출 | Jetson 쪽 Python (이 저장소 밖) |
