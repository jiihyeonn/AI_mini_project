<div align="center">

# 🛡️ LeakGuard

### U-Net 기반 전기차 세정 도크 누출 감지 · 페일세이프 차단 시스템

카메라가 누출을 감지하면 Raspberry Pi가 판정값을 안전 프레임으로 중계하고,<br>
STM32가 통신 상태까지 판단해 펌프와 도크 전원을 직접 차단합니다.

</div>

---

## 📌 Project Overview

LeakGuard는 전기차 세정 도크에서 발생하는 액체 누출을 영상으로 감지하고, 위험 단계에 따라 설비를 자동 제어하는 시스템입니다.

이 프로젝트의 핵심은 **“보는 장치”와 “끊는 장치”를 분리한 것**입니다. Jetson Nano는 U-Net 추론으로 누출 상태를 판단하지만, 실제 부하 차단은 실시간성이 높은 STM32가 담당합니다. 상위 Linux 노드가 멈추거나 통신이 끊겨도 STM32가 이를 위험으로 판단해 스스로 안전 상태로 전환합니다.

| 항목 | 내용 |
| --- | --- |
| 시스템 구성 | Jetson Nano + Raspberry Pi + NUCLEO-F411RE |
| AI 판정값 | `state`, `area`, `spread`, `zone` |
| 네트워크 구간 | Jetson → Raspberry Pi: TCP/IP, 10 Hz |
| 제어 구간 | Raspberry Pi ↔ STM32: HC-06 Bluetooth SPP / UART |
| 안전 제어 | 7-state FSM, Relay 2채널, Servo Wiper, LED, Buzzer |
| 데이터 저장 | MariaDB 비동기 로깅, 실시간 조회, 시간대별 통계 |
| 주요 언어 | C, SQL, PHP, Python |

> **판정은 Jetson, 중계와 기록은 Raspberry Pi, 최종 차단은 STM32.**

---

## 📂 Contents

- [👨‍💻 My Part](#-my-part)
- [🧩 System Architecture](#-system-architecture)
- [📡 Communication Protocol](#-communication-protocol)
- [🍓 Raspberry Pi Socket Server](#-raspberry-pi-socket-server)
- [🗄️ MariaDB Logging](#-mariadb-logging)
- [🔧 STM32 Safety Controller](#-stm32-safety-controller)
- [🧪 Troubleshooting & Design Decisions](#-troubleshooting--design-decisions)
- [🌳 Development Environment](#-development-environment)
- [🚀 Build & Run](#-build--run)
- [📁 Repository Guide](#-repository-guide)

---

## 👨‍💻 My Part

저는 이 프로젝트에서 **AI 판정 결과가 실제 하드웨어 차단으로 이어지는 전체 구간**을 담당했습니다.

| 담당 | 구현 내용 |
| --- | --- |
| **Raspberry Pi Socket** | TCP 서버, 스트림 조립, 입력 검증, RFCOMM/UART 중계, 양방향 텔레메트리 |
| **Communication Protocol** | 12 B 명령 프레임, 8 B 텔레메트리, SEQ, CRC16-CCITT-FALSE, 재동기화 규칙 |
| **MariaDB** | 비동기 writer, 1초 샘플링, 상태 전이 이벤트, 실시간 조회 및 시간대별 리포트 |
| **STM32F411RE** | UART 링버퍼, 패킷 파서, 7-state 안전 FSM, 릴레이·서보·LED·부저 드라이버 |
| **Fail-safe 설계** | 통신 타임아웃 차단, de-energize-to-trip, 래치와 수동 복구 조건, 비대칭 히스테리시스 |

AI 모델 학습과 Jetson Nano의 U-Net 추론부는 팀 연동 파트이며, 이 README에서는 제가 맡은 **Raspberry Pi → MariaDB → STM32** 구간을 중심으로 설명합니다.

### 구현 포인트

- TCP의 메시지 경계가 보장되지 않는 문제를 **개행 기반 누적 버퍼**로 처리했습니다.
- 사람이 읽는 TCP 텍스트를 무선 구간에 적합한 **고정 길이 CRC 바이너리 프레임**으로 변환했습니다.
- DB 지연이 제어 명령을 늦추지 않도록 **중계 루프와 INSERT 작업을 분리**했습니다.
- ISR에서는 수신 바이트만 링버퍼에 넣고, 파싱과 제어는 메인 루프에서 수행했습니다.
- 마지막 정상 프레임의 수신 시각을 STM32가 직접 감시해 **상위 시스템 장애도 안전 입력**으로 처리했습니다.

---

## 🧩 System Architecture

```mermaid
flowchart LR
    CAM[USB Camera] --> JETSON[Jetson Nano<br/>U-Net Inference]
    JETSON -- "TCP :5000<br/>state area spread zone" --> PI[Raspberry Pi<br/>Socket Gateway]
    PI -- "12 B + CRC16<br/>RFCOMM / HC-06" --> MCU[STM32F411RE<br/>Safety FSM]
    MCU -- "8 B Telemetry<br/>SEQ · FSM · FLAGS" --> PI
    PI -. "Async Queue" .-> DB[(MariaDB)]
    DB --> REPORT[leak_tail<br/>leak_report<br/>Web Graph]
    MCU --> RELAY[Pump / Dock Relay]
    MCU --> SERVO[Servo Wiper]
    MCU --> ALARM[LED / Buzzer]

    classDef mine fill:#e8f4ff,stroke:#1677ff,stroke-width:2px;
    class PI,MCU,DB,REPORT,RELAY,SERVO,ALARM mine;
```

### 설계 의도

1. **판정과 차단의 물리적 분리**  
   Linux 기반 장치는 부팅, 스케줄링, 프로세스 정지로 지연될 수 있으므로 실제 차단은 베어메탈 MCU에서 수행합니다.

2. **통신 장애도 위험으로 처리**  
   정상값을 마지막 상태로 계속 유지하지 않습니다. 유효 프레임이 500 ms 끊기면 `COMM_WARN`, 1.5 s 끊기면 `COMM_TRIP`으로 전환합니다.

3. **DB를 안전 경로에서 분리**  
   MariaDB가 느리거나 중단되어도 TCP → STM32 중계와 차단 동작은 그대로 유지됩니다.

4. **양방향 관찰 가능성 확보**  
   STM32는 마지막으로 처리한 SEQ와 FSM, latch, communication 상태를 되돌려주므로 실제 제어기의 상태를 Pi에서 확인할 수 있습니다.

### 데이터 흐름

```text
1. Jetson  : U-Net 결과를 "state area spread zone\n"으로 전송
2. Pi      : 한 줄을 조립하고 값의 범위를 검증
3. Pi      : SEQ와 CRC16을 붙인 12바이트 명령 프레임 생성
4. STM32   : STX → LEN → CRC를 검증한 뒤 안전 FSM 실행
5. STM32   : 릴레이·와이퍼·LED·부저 제어
6. STM32   : 현재 FSM과 플래그를 8바이트 텔레메트리로 회신
7. Pi      : 명령 샘플과 FSM 전이를 MariaDB writer 큐에 적재
```

---

## 📡 Communication Protocol

### 1. Jetson Nano → Raspberry Pi

TCP `5000` 포트로 공백 구분 정수 4개와 개행을 전송합니다.

```text
"{state} {area} {spread} {zone}\n"

예시: 2 500 1 1
```

| 필드 | 의미 |
| --- | --- |
| `state` | `0` NORMAL / `1` SMALL_LEAK / `2` WARNING / `3` DANGER / `4` SENSOR_ERR |
| `area` | Monitoring ROI 대비 누출 면적, 0.01% 단위 (`500` = 5.00%) |
| `spread` | 확산 확정 플래그 `0` 또는 `1` |
| `zone` | 충전 단자 위험 구역 침범 플래그 `0` 또는 `1` |

### 2. Raspberry Pi → STM32

검증된 값을 **12바이트 Little-endian 프레임**으로 변환합니다.

| Offset | Size | Field | Value |
| ---: | ---: | --- | --- |
| 0–1 | 2 B | STX | `0x55 0xAA` |
| 2 | 1 B | LEN | `0x07` |
| 3 | 1 B | SEQ | `0`~`255` 순환 |
| 4 | 1 B | STATE | Jetson 판정 단계 |
| 5–6 | 2 B | AREA | `int16`, 0.01% 단위 |
| 7–8 | 2 B | SPREAD | `int16`, 현재는 0/1 |
| 9 | 1 B | ZONE | 0/1 |
| 10–11 | 2 B | CRC16 | Offset 2–9 대상 |

CRC는 `CRC16-CCITT-FALSE`(`poly=0x1021`, `init=0xFFFF`)를 사용합니다.

```text
검증 벡터
state=1, area=500, spread=-30, zone=1, seq=42
55 AA 07 2A 01 F4 01 E2 FF 01 55 33
```

### 3. STM32 → Raspberry Pi

STM32는 매 제어 주기마다 **8바이트 텔레메트리**를 반환합니다.

| Offset | Size | Field | Value |
| ---: | ---: | --- | --- |
| 0–1 | 2 B | STX | `0xA5 0x5A` |
| 2 | 1 B | LEN | `0x03` |
| 3 | 1 B | SEQ | 마지막 정상 명령 SEQ 에코 |
| 4 | 1 B | FSM | 현재 안전 상태 `0`~`6` |
| 5 | 1 B | FLAGS | bit0: latched, bit1: comm_ok |
| 6–7 | 2 B | CRC16 | Offset 2–5 대상 |

명령 프레임은 [`server.c`](AI_mini_project/raspberry_code/server.c)의 `build_packet()`과 [`packet.c`](AI_mini_project/My/ap/packet.c)의 파서가 **바이트 단위로 동일한 규격**을 사용합니다.

---

## 🍓 Raspberry Pi Socket Server

📂 [`AI_mini_project/raspberry_code/server.c`](AI_mini_project/raspberry_code/server.c)

Raspberry Pi 서버는 단순 포워더가 아니라 **TCP와 UART 사이의 프로토콜 게이트웨이**입니다.

### `select()` 기반 다중 I/O 처리

하나의 메인 루프에서 다음 입력을 함께 감시합니다.

- TCP listen socket: Jetson 신규 연결 수락
- TCP client socket: 추론 결과 수신
- `/dev/rfcomm0`: STM32 텔레메트리 수신

새 Jetson 연결이 들어오면 기존 연결을 정리하고 새 연결을 사용합니다. TCP 수신에는 `TCP_NODELAY`를 적용해 작은 상태 패킷의 지연을 줄였습니다.

### TCP 스트림 조립과 입력 검증

TCP는 한 번의 `read()`가 한 메시지와 일치하지 않으므로, 수신 바이트를 128 B 줄 버퍼에 누적한 뒤 `\n`이 들어왔을 때만 파싱합니다.

```text
TCP bytes → line buffer → sscanf(4 fields) → range check → binary frame
```

- 4개 필드를 모두 읽지 못한 줄은 폐기
- `state`가 `0~4` 범위를 벗어나면 프로토콜 불일치로 경고 후 폐기
- `area`는 STM32의 `int16` 범위에 맞춰 `0~32767`로 제한
- `spread`, `zone`은 `0/1`로 정규화
- 128자를 넘는 비정상 줄은 버퍼를 초기화

### 제어 명령 우선 전송

처리 순서를 아래와 같이 고정했습니다.

```text
입력 검증 → 프레임 생성 → STM32 전송 → DB 큐 적재
```

DB 로깅보다 STM32 전송을 먼저 수행합니다. 시리얼 출력이 밀릴 때도 `poll()` 대기를 200 ms로 제한해 한 번의 정체가 서버 전체를 무기한 멈추지 않도록 했습니다.

### 양방향 진단

```text
-> STM32  seq= 42 state=3 DANGER    area= 500(5.00%) spread=1 zone=1
<- fsm = DANGER   , latched = 1 , comm_ok = 1
```

- `->`: Jetson에서 받아 STM32로 보낸 값
- `<-`: STM32가 실제로 반환한 FSM과 안전 플래그
- `--dump`: 원시 UART 바이트 출력
- `--nodb`: DB 없이 통신 경로만 독립 실행
- `--dblog`: DB 큐에 적재하려는 행까지 출력
- `--avg=N`: 최근 N초 DB 집계를 주기적으로 출력

---

## 🗄️ MariaDB Logging

📂 [`AI_mini_project/raspberry_code/leak_db.c`](AI_mini_project/raspberry_code/leak_db.c)  
📂 [`AI_mini_project/raspberry_code/MariaDB/leakdb/`](AI_mini_project/raspberry_code/MariaDB/leakdb/)

MariaDB는 안전 제어와 분리된 **운영·분석 경로**입니다. DB 연결이나 쿼리에 실패해도 중계 서버는 계속 동작합니다.

### 비동기 Producer–Consumer 구조

```mermaid
flowchart LR
    LOOP[select Main Loop] -- "SQL request push" --> QUEUE[64-slot Ring Queue]
    QUEUE --> WRITER[DB Writer Thread]
    WRITER --> DB[(MariaDB)]
    DB --> STATS[Statistics Thread]

    LOOP -. "never waits for INSERT" .-> MCU[STM32 Transmission]
```

- 메인 스레드는 SQL 요청을 큐에 넣고 즉시 중계 작업으로 복귀
- 별도 writer 스레드가 전용 MariaDB connection으로 `INSERT` 수행
- 통계 스레드는 writer와 다른 connection으로 `SELECT` 수행
- 큐가 가득 차면 로그를 버리고 drop count만 증가시켜 **제어 경로 지연을 방지**
- 큐 적재 시각을 저장해 writer가 늦게 실행되어도 실제 사건 시각을 보존

### 데이터 모델

| Table | 기록 시점 | 목적 |
| --- | --- | --- |
| `leak_sample` | 기본 1초마다 + `state` 변경 즉시 | 시간대별 평균 면적, 누수 시간 비중, 최대값 |
| `leak_event` | STM32의 FSM 또는 latch 변경 순간 | 상태 전이 원인, 발생 횟수, 직전 상태 지속 시간 |
| `fsm_code` | 고정 코드 테이블 | STM32 FSM 번호와 이름 매핑 |
| `leak_state_code` | 고정 코드 테이블 | Jetson 판정 번호와 이름 매핑 |

Jetson의 10 Hz 데이터를 전부 저장하면 하루 약 86만 행이 생성되므로, 일반 상태는 1초로 다운샘플링하고 중요한 전이는 별도 이벤트 테이블에 보존했습니다.

### 조회 도구

| 도구 | 용도 |
| --- | --- |
| `leak_tail` | 새 sample/event를 시간순으로 병합해 실시간 확인 |
| `leak_report` | 시간대별 누수 비중·평균 면적·발생 횟수·지속 시간 집계 |
| `leakGraph.php` | 브라우저 기반 시간대별 통계 그래프 |
| SQL View | `v_leak_by_hour`, `v_event_by_hour`, `v_leak_by_dow_hour` |

`server --dblog`는 **큐에 넣으려는 값**, `leak_tail`은 **DB에 실제 저장된 값**을 보여줍니다. 두 출력을 비교하면 문제 범위를 writer 또는 MariaDB 쪽으로 빠르게 좁힐 수 있습니다.

---

## 🔧 STM32 Safety Controller

📂 [`AI_mini_project/My/`](AI_mini_project/My/)

NUCLEO-F411RE의 STM32F411RE Cortex-M4를 84 MHz로 구동하며, RTOS 없이 **협력형 슈퍼루프**로 동작합니다.

### 실행 주기

| 주기 | 작업 |
| --- | --- |
| 매 루프 | UART 링버퍼에서 최대 64 B를 꺼내 패킷 파싱 |
| 10 ms | 버튼 디바운스, LED 패턴, 부저 패턴 갱신 |
| 100 ms | 안전 FSM 판정, 출력 제어, 텔레메트리 송신 |
| 200 ms | Heartbeat LED 토글 |

### UART 수신 구조

```text
USART1 RX Interrupt
        ↓  1 byte push only
256 B Ring Buffer
        ↓
Main Loop Packet Parser
        ↓
STX → LEN → CRC → Command Update
```

ISR 안에서는 프레임을 해석하거나 로그를 출력하지 않습니다. 한 바이트를 링버퍼에 넣고 다음 수신 인터럽트를 재등록하는 일만 수행해 인터럽트 점유 시간을 최소화했습니다.

파서는 손상된 프레임을 만났을 때 현재 바이트가 새 STX의 시작인지 다시 확인해 다음 프레임에서 자동 재동기화합니다. **CRC를 통과한 프레임에서만** 마지막 정상 수신 시각을 갱신하므로 노이즈가 통신 정상으로 오인되지 않습니다.

### 7-State Safety FSM

| State | Relay | Wiper | 표시 | 핵심 동작 |
| --- | --- | --- | --- | --- |
| `INIT` | 전부 차단 | PARK | 3색 점멸 | 첫 유효 패킷 대기 |
| `NORMAL` | 펌프·도크 통전 | PARK | 녹색 | 정상 운전 |
| `CAUTION` | 펌프·도크 통전 | PARK | 황색 | 미량 누출 경고 |
| `LEAK` | **펌프 차단** | 5초 지속 시 1회 왕복 | 황색 점멸 | 누출액 제거, 도크 전원 유지 |
| `DANGER` | **전부 차단** | PARK | 적색 빠른 점멸 | 차단 즉시, 5초 지속 시 latch |
| `COMM_WARN` | **펌프 차단** | PARK | 황·적 교대 | 정상 프레임 500 ms 미수신 |
| `COMM_TRIP` | **전부 차단** | PARK | 적색 빠른 점멸 | 1.5 s 미수신, 즉시 latch |

### 판정 우선순위

```text
통신 두절(≥1.5 s) > latch 유지 > 통신 경고(≥0.5 s) > 비전 판정
```

비전 판정은 Jetson의 `state`와 STM32가 `area`로 다시 계산한 단계를 비교해 **더 위험한 값**을 선택합니다.

| 조건 | 결과 |
| --- | --- |
| `area ≥ 0.30%` | `CAUTION` |
| `area ≥ 1.50%` | `LEAK` |
| `area ≥ 3.50%` | `DANGER` |
| `zone == 1` | 면적과 무관하게 즉시 `DANGER` |
| `spread == 1` | `CAUTION` 이상에서 한 단계 승격 |

### Fail-safe 정책

- **de-energize-to-trip**: 부하는 릴레이의 NO 접점에 연결해 MCU 정지·전원 상실·단선 시 차단됩니다.
- **초기화 즉시 차단**: 다른 주변장치보다 릴레이를 먼저 안전 상태로 초기화합니다.
- **차단 먼저, 표시와 로그는 나중**: 상태 전이 시 부하 차단을 가장 먼저 실행합니다.
- **즉시 승격, 지연 완화**: 위험 단계 상승은 1프레임, 완화는 3프레임(300 ms)을 요구해 안전성과 릴레이 채터링 방지를 함께 확보했습니다.
- **차단과 latch 분리**: `DANGER` 진입 시 차단은 즉시 수행하고, 5초 연속 유지될 때만 수동 복구가 필요한 latch를 겁니다.
- **조건부 수동 복구**: 통신이 회복되고, 위험 구역 침범이 없고, 면적과 판정 단계가 안전 범위로 내려온 뒤에만 B1 버튼으로 latch를 해제할 수 있습니다.

---

## 🧪 Troubleshooting & Design Decisions

| 문제 | 원인 | 해결 |
| --- | --- | --- |
| TCP 데이터가 잘리거나 여러 줄이 한 번에 들어옴 | TCP는 메시지가 아닌 byte stream | 개행까지 누적하는 line buffer 구현 |
| UART 노이즈 후 패킷 정렬이 계속 어긋남 | 고정 위치만 믿는 파서 | STX/LEN/CRC 검증 + 다음 STX 자동 재동기화 |
| DB 응답이 느릴 때 차단 명령까지 지연됨 | 메인 루프에서 동기 `mysql_query()` 실행 | 64-slot queue + writer thread로 분리 |
| DB에 초당 10행 저장되어 SD 카드 부담 증가 | 추론 프레임 전체 저장 | 1초 sample + 상태 전이 event로 분리 |
| Jetson 또는 Pi가 멈추면 마지막 정상 상태가 유지됨 | 통신 장애를 판정에 포함하지 않음 | STM32가 정상 CRC 프레임 age를 직접 감시 |
| 순간 오검출마다 수동 reset 필요 | DANGER 진입과 동시에 latch | 차단은 즉시, latch는 5초 연속일 때만 적용 |
| 경계값에서 릴레이가 반복 동작 | 상승·하강에 같은 조건 적용 | 상승 1프레임 / 하강 3프레임 비대칭 히스테리시스 |
| ISR 처리 중 다음 UART byte 유실 가능 | ISR에서 파싱·로그까지 수행 | ISR은 ring buffer push만 수행 |

---

## 🌳 Development Environment

| 구분 | Raspberry Pi | STM32F411RE | Database |
| --- | --- | --- | --- |
| OS / Platform | Raspberry Pi OS / Linux | NUCLEO-F411RE | MariaDB |
| Language | C, POSIX API, pthread | C, STM32 HAL | SQL, C client, PHP |
| Build | GCC + Make | CMake + Ninja + arm-none-eabi-gcc | Make + MariaDB client |
| I/O | TCP socket, `select()`, RFCOMM | USART, GPIO, TIM PWM | Async writer, read-only tools |
| Debug | Console, `--dump`, `--dblog` | USART2 115200 8N1 | `leak_tail`, `leak_report` |

### 주요 하드웨어

| 기능 | 연결 |
| --- | --- |
| Raspberry Pi ↔ HC-06 | Bluetooth SPP, `/dev/rfcomm0` |
| HC-06 ↔ STM32 | USART1 PA9/PA10, 현재 9600 8N1 |
| Debug UART | USART2 PA2/PA3, 115200 8N1 |
| Pump / Dock Relay | PC0 / PC1, 2-channel |
| Servo Wiper | PA0, TIM2 CH1, 50 Hz |
| Buzzer | PA6, TIM3 CH1 PWM |
| Status LED | PB12 / PB13 / PB14 |
| Reset Button | PC13, 10 ms polling debounce |

> `/dev/rfcomm0`은 Bluetooth socket이므로 서버 실행 인자의 baud 값이 물리 UART 속도를 결정하지 않습니다. 실제 속도는 HC-06 설정과 STM32의 `HW_UART_BAUD_LINK`가 일치해야 합니다.

---

## 🚀 Build & Run

### 1. STM32 Firmware

```powershell
cd AI_mini_project
cmake --preset Debug
cmake --build build/Debug
```

생성된 `build/Debug/AI_mini_project.elf`를 STM32CubeProgrammer 또는 ST-Link로 플래싱합니다.

### 2. Raspberry Pi Server

```bash
cd AI_mini_project/raspberry_code

make deps
sudo rfcomm bind 0 <HC-06_MAC> 1
make run
```

기본 실행값은 TCP `5000`, `/dev/rfcomm0`, `115200`입니다. 실행 옵션은 Make target 또는 변수로 바꿀 수 있습니다.

```bash
make dump                         # raw UART bytes
make nodb                         # relay only, no database
make dblog                        # print queued DB rows
make avg AVG=30                   # 30-second DB summary
make run DEV=/dev/ttyUSB0 PORT=5001 BAUD=115200
```

### 3. MariaDB

```bash
cd AI_mini_project/raspberry_code

make db                           # schema / account / views
make report                       # leak_tail + leak_report
make tail                         # live rows
make web                          # deploy leakGraph.php
```

```bash
cd MariaDB/leakdb
make show DAYS=7                  # hourly report for the last 7 days
make week DAYS=7                  # weekday × hour report
```

### 4. 동작 순서

1. STM32 펌웨어 플래싱 후 전원 인가 — `INIT`, relay all-cut 상태 확인
2. Raspberry Pi에서 HC-06 RFCOMM bind 후 server 실행
3. Jetson 실시간 추론 실행 후 Pi의 TCP `5000` 포트로 연결
4. Pi 콘솔에서 `-> STM32`, `<- fsm` 로그 확인
5. 누출 단계에 따른 relay, wiper, LED, buzzer 동작 확인
6. `leak_tail` 또는 `leak_report`로 DB 적재 결과 확인

Jetson 학습·추론 실행 방법은 [`UNet-main/README.md`](UNet-main/README.md)와 [`UNet-main/Jetson Nano/README.md`](UNet-main/Jetson%20Nano/README.md)를 참고하세요.

---

## 📁 Repository Guide

```text
AI_project/
├── README.md                              # 전체 프로젝트 소개
├── LeakGuard_발표자료.pptx
├── LeakGuard_발표_면접_대본.md
│
├── AI_mini_project/                       # ★ 본인 담당 영역
│   ├── My/
│   │   ├── ap/
│   │   │   ├── ap.c                      # 협력형 슈퍼루프
│   │   │   ├── packet.c/.h               # 12 B/8 B protocol + CRC16
│   │   │   └── safety_fsm.c/.h            # 7-state fail-safe FSM
│   │   ├── hw/hw_def.h                    # pin / timer / baud config
│   │   └── hw/driver/                     # UART, relay, servo, LED, buzzer, button
│   │
│   ├── raspberry_code/                    # ★ 본인 담당 영역
│   │   ├── server.c                       # TCP ↔ RFCOMM gateway
│   │   ├── leak_db.c/.h                   # async MariaDB logger
│   │   ├── Makefile
│   │   └── MariaDB/
│   │       ├── leakdb/
│   │       │   ├── schema.sql             # tables / code maps / views
│   │       │   ├── leak_tail.c            # live DB monitor
│   │       │   └── leak_report.c          # hourly statistics
│   │       └── html/leakGraph.php         # web graph
│   │
│   ├── Core/ · Drivers/                   # CubeMX / STM32 HAL generated code
│   ├── README.md                          # STM32 firmware details
│   └── README_구조.md                     # system / firmware architecture
│
└── UNet-main/                             # 팀 연동 영역
    ├── src/                               # U-Net training pipeline
    └── Jetson Nano/                       # realtime inference / TCP sender
```

> `raspberry_code/MariaDB/db_query_c`, `sql_client`, `sensor*.php`는 이전 실습·참고 코드입니다. LeakGuard의 실제 DB 경로는 `leak_db.c`, `MariaDB/leakdb/`, `MariaDB/html/leakGraph.php`입니다.

---

## 📚 Detailed Documents

- [STM32 Firmware README](AI_mini_project/README.md)
- [System Architecture](AI_mini_project/README_구조.md)
- [Raspberry Pi Server README](AI_mini_project/raspberry_code/README_PI.md)
- [Presentation & Interview Script](LeakGuard_발표_면접_대본.md)
- [STM32 Firmware PDF](AI_mini_project/docs/Leak_Guard_STM32_펌웨어.pdf)
- [Raspberry Pi Server PDF](AI_mini_project/docs/Leak_Guard_RaspberryPi_서버.pdf)
- [Communication Architecture PDF](UNet-main/output/pdf/LeakGuard_Communication_Architecture_KO.pdf)

---

<div align="center">

**LeakGuard는 AI가 누출을 보는 데서 끝나지 않고, 통신 장애까지 고려해 실제 하드웨어를 안전하게 차단하도록 설계한 프로젝트입니다.**

</div>
