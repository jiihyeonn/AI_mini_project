# Leak Guard — Raspberry Pi (server)

세정 도크 누출 감지 시스템의 **Pi 중계 서버**입니다.
Jetson 의 판정 결과를 받아 STM32 로 넘기고, STM32 가 돌려주는 상태를 로그로 띄웁니다.

```
 Jetson(Python) ──TCP 텍스트──▶ Pi(server.c) ──12B CRC / HC-06──▶ STM32
                                             ◀── 텔레메트리 8B ──
```

| 노드 | 코드 | 위치 |
| --- | --- | --- |
| Jetson | Python 전송 스크립트 | Jetson 로컬 (**이 저장소에 없음**) |
| **Raspberry Pi** | **`server.c`** | **이 폴더** |
| STM32 | `My/` 펌웨어 | 저장소 루트 |

판정 로직은 Jetson 에, 차단 로직은 STM32 에 있고 Pi 는 **중계와 로깅만** 합니다 —
Pi 가 죽으면 STM32 가 통신 두절로 스스로 차단합니다(`COMM_TRIP`).

| 파일 | 역할 |
| --- | --- |
| `server.c` | TCP 수신 · 12B 패킷 포장 · 시리얼 송수신 (중계 본체) |
| `leak_db.c` / `leak_db.h` | 누수 로그를 MariaDB 에 남김 (서버에 링크, 없어도 중계는 동작) |
| `Makefile` | 빌드 · 실행 · DB 준비 (`make help`) |
| `MariaDB/leakdb/` | 스키마(`schema.sql`) · 실시간 로그(`leak_tail.c`) · 시간대 리포트(`leak_report.c`) · 전용 `Makefile` |
| `MariaDB/html/leakGraph.php` | 시간대별 통계 웹 그래프 |

`MariaDB/` 의 나머지(`db_query_c/`, `sql_client/`, `sensor*.php`)는 **이전 프로젝트 코드**로
Leak Guard 와 무관합니다.

---

## 빌드 · 실행

```bash
make deps                 # 최초 1회 : build-essential + mariadb + libmariadb-dev-compat
sudo rfcomm bind 0 <HC-06_MAC> 1     # 최초 1회 : HC-06 페어링(PIN 1234) 후 bind

make                      # server 빌드
make run                  # ./server 5000 /dev/rfcomm0 115200
make dblog                # --dblog : DB 에 남기는 행을 화면에도 출력
make dump                 # --dump  : 원시 수신 바이트 출력 (진단용)
make nodb                 # --nodb  : DB 로깅 없이 중계만
make avg                  # --avg=10  : 10초마다 DB 집계 한 줄 (make avg AVG=30)
make clean                # 빌드 산출물 삭제 (make distclean : 조회 도구까지)
```

실행 인자는 make 변수로 덮어씁니다 — `make run DEV=/dev/ttyUSB0 PORT=5001`.
`--dblog` 는 `DBLOG=1` 로도 붙일 수 있어 다른 타깃과 조합됩니다 — `make dump DBLOG=1`.
직접 실행할 때 인자는 `[TCP_PORT] [SERIAL_DEV] [BAUD]` 순이며 `--dump` / `--nodb` /
`--dblog` / `--avg[=N]` 는 어디에 와도 됩니다.
기본값은 `5000 /dev/rfcomm0 115200` 이고, `--avg` 는 값을 생략하면 10초입니다.
**값은 `=` 로 붙여 씁니다**(`--avg=30`) — 띄어 쓰면 위치 인자 계산이 밀려
`dev` 나 `baud` 자리를 먹습니다.

Makefile 없이 직접 빌드한다면:

```bash
gcc -Wall -O2 -o server server.c leak_db.c -lmysqlclient -lpthread
```

`server.c` 만으로는 링크가 안 됩니다 — `leak_db.c` 가 함께 필요합니다
(빌드에는 필요하지만, 실행 중 DB 접속 실패는 무해합니다).

> **BAUD 인자는 `/dev/rfcomm0` 에서 무시됩니다.** 블루투스 소켓이라 termios 보드레이트가
> 적용되지 않습니다. 실제 물리 속도를 정하는 건 **HC-06 모듈 설정값**과 STM32 쪽
> **`HW_UART_BAUD_LINK`**(현재 9600) 둘뿐입니다. USB-TTL 유선(`/dev/ttyUSB0`)으로 바꿀 때만
> 이 인자가 의미를 갖습니다.

Linux 전용입니다. Windows 에서는 WSL 또는 Pi SSH 로 실행하세요.

---

## Jetson 이 보내야 하는 형식

TCP 로 접속해 추론 프레임마다 **공백 구분 정수 4개 + 개행** 한 줄을 보냅니다.

```
"{state} {area} {spread} {zone}\n"      예) "2 500 1 1\n"
```

| 필드 | 의미 |
| --- | --- |
| `state` | Jetson 판정 단계 — `0` NORMAL / `1` SMALL_LEAK / `2` WARNING / `3` DANGER (`4` 센서오류는 예약, 현재 미사용) |
| `area` | 누출 면적, **0.01% 단위** (`500` = 5.00%) |
| `spread` | 확산 확정 플래그 `0`/`1` (Jetson analyzer 의 `spreading`) |
| `zone` | 충전 단자 침범 `0`/`1` |

> `state` 값은 Jetson `leakguard/tcp_client.py` 의 `LEVEL_TO_STATE` 가 원본이고, STM32 `My/ap/packet.h` 의 `PKT_STATE_*` 가 이를 따라갑니다. server 는 해석하지 않고 그대로 중계합니다.

- **100ms 주기(초당 10회)** 전송을 기준으로 STM32 의 FSM 임계값이 잡혀 있습니다.
- 4개가 다 파싱되지 않는 줄은 **조용히 버려집니다**. 128자를 넘으면 줄 버퍼가 리셋됩니다.
- `state` 가 `0~4` 밖이면 그 줄은 버리고 **화면에 경고를 찍습니다** — 프로토콜 불일치를 조용히 넘기지 않기 위함입니다. `area` 는 STM32 에서 int16 으로 읽히므로 `0~32767` 로 자르고, `spread`/`zone` 은 0/1 로 정규화한 뒤 보냅니다.
- SEQ 는 Jetson 이 아니라 **server 가 붙입니다**(0~255 순환).
- 접속은 1개만 유지됩니다 — 새 접속이 들어오면 기존 연결을 닫습니다.

---

## 화면 출력 읽는 법

```
-> STM32  seq= 42 state=3 DANGER     area=  500( 5.00%) spread=1 zone=1
<- fsm = DANGER    , latched = 1 , comm_ok = 1
```

- `->` Jetson 에게 받아 STM32 로 내보낸 값. 괄호 안은 면적을 %로 환산한 값이고, `state` 옆 이름은 Jetson 이 내린 판정입니다. 전송 실패 시 `[전송실패 w=.. errno=..]` 가 붙습니다.
- `<-` STM32 텔레메트리. 이 줄이 아예 안 오면 STM32 → Pi 방향이 막힌 것입니다(`--dump` 로 확인).
- `fsm` 값: `INIT NORMAL CAUTION LEAK DANGER COMM_WARN COMM_TRIP`
  (이 순서는 STM32 `safety_fsm.h` 의 `fsm_state_t` 와 **반드시 일치**해야 합니다)
- `latched=1` 이면 STM32 가 래치된 상태입니다. 원인이 사라진 뒤 보드의 B1 을 눌러야 풀립니다.

### `--dblog` : DB 에 남기는 행도 같이 보기

기본 실행에서는 DB 로 들어가는 값이 화면에 안 보입니다. `--dblog` 를 주면 남기는 행을
**넣는 그 자리에서** 같이 찍습니다.

```
[db:event ]  14:22:07  seq= 12  CAUTION   -> LEAK      (직전 7s) | area=  2.10% spread=1 zone=0 latch=0 comm=1
[db:sample]* 14:22:07  seq= 12  state=2 WARNING    area=  2.10% spread=1 zone=0 | fsm=LEAK      latch=0 comm=1
```

- `[db:sample]` 뒤의 **`*`** 는 1초 주기가 아니라 **`state` 가 바뀌어서** 남긴 행이라는 뜻입니다
  (전이 순간을 다운샘플링 때문에 놓치지 않았다는 확인).
- `[db:event ]` 는 FSM/latch 가 바뀐 순간에만 나옵니다. 뒤의 `area/spread/zone` 은 전이 시점의
  마지막 명령값이라 **왜 그 상태로 갔는지**를 이 한 줄로 읽을 수 있습니다.
- 샘플 줄의 `fsm` 이 `state` 보다 한 박자 늦어 보이는 것은 정상입니다. 그 시점까지 **받은**
  텔레메트리를 싣기 때문이고, 그 명령에 대한 STM32 의 반응은 다음 줄의 `[db:event]` 로 옵니다.
- 이 줄은 "큐에 넣었다"는 뜻이지 "DB 에 들어갔다"가 아닙니다. 실제 INSERT 는 writer 스레드가
  하고, 실패하면 `[leakdb] 쿼리 실패` 가 따로 뜹니다. 종료할 때 `큐 적재 N행 / INSERT 성공 N행`
  으로 둘을 대조해 줍니다 — 이 둘이 다르면 DB 쪽 문제입니다.

### `--avg[=N]` : N초마다 DB 를 집계해 한 줄

초당 10줄은 눈으로 못 읽습니다. `--avg` 는 **DB 에 실제로 들어간 값**을 N초마다 집계해
한 줄로 요약합니다.

```
[db:avg 10s] n= 10  area 평균  0.42% / 최대  3.61%  누수  30%(누수중 평균  1.38%)  DANGER=1 zone=0 ERR=0 latch=0
```

- 집계는 `leak_db.c` 의 **별도 스레드(`db_stats`)** 가 자기 커넥션으로 합니다. `server.c` 의
  `select()` 루프는 전혀 건드리지 않으므로 중계가 늦지 않습니다. INSERT 를 하는 writer
  스레드와도 커넥션이 분리되어 있어, 집계 쿼리가 느려도 INSERT 큐가 막히지 않습니다.
- `leak_sample` 은 1초 다운샘플이라 10초 창의 `n` 은 대략 10 입니다. 원 프레임 10Hz 전부의
  평균이 아니라 **DB 에 남은 값의 평균**입니다.
- `최근 구간에 샘플 없음` 이 뜨면 Jetson 이 안 보내는 중이거나 INSERT 가 실패하는 중입니다.
  평균 0.00% 로 찍어 "정상"으로 오해하지 않게 일부러 문구를 구분했습니다.
- `--nodb` 와 같이 쓰면 읽을 DB 가 없으므로 아무것도 안 나옵니다(안내만 뜹니다).
- 더 긴 기간의 통계는 `leak_report` 담당입니다(아래 "시간대 통계 보기").

### 오검출로 래치가 걸리는 문제는 Pi 가 아니라 STM32 에서 막습니다

웹캠 앞으로 **손이 지나가기만 해도** Jetson 이 DANGER 를 올립니다
(`analyzer.py` 의 `danger_overlap` 은 단 1프레임, 20픽셀이면 성립합니다).
이걸 Pi 에서 붙잡아 두는 방식(`--hold`)을 한때 넣었다가 **되돌렸습니다** —

- Pi 가 죽거나 재시작하면 필터가 통째로 사라져 첫 프레임에 그대로 래치됩니다.
- 붙잡는 동안 STM32 에 낡은 `area` 가 가서, STM32 의 독립 면적 판정
  (`fsmLevelFromArea`)까지 눈이 멉니다. 이중화가 그 시간 동안 사라집니다.
- *판정은 Jetson, 차단은 STM32, Pi 는 중계만* 이라는 설계에 어긋납니다.

지금은 STM32 가 **차단과 래치를 분리**해서 처리합니다
(`safety_fsm.h` 의 `FSM_LATCH_CONFIRM`):

| | 동작 |
| --- | --- |
| DANGER 진입 → 릴레이 차단 | **즉시** (안전 여유가 줄지 않습니다) |
| DANGER 진입 → 래치 | **DANGER 가 5초 연속 유지될 때만** |

스친 손은 0.2초 차단됐다가 스스로 복귀하고, 진짜 위험만 5초 뒤 래치되어
B1 을 요구합니다. 래치가 걸리는 순간 디버그 UART 에
`[FSM] DANGER held 50 frames -> latched` 가 찍힙니다.

따라서 **server 는 판정에 일절 개입하지 않습니다.** 받은 줄을 그대로 12바이트로
포장해 내보낼 뿐입니다.

---

## 프로토콜 요약

**Pi → STM32 (12바이트, Little-endian)**

```
 0-1 STX 55 AA | 2 LEN=7 | 3 SEQ | 4 STATE | 5-6 AREA | 7-8 SPREAD | 9 ZONE | 10-11 CRC16
 CRC16-CCITT-FALSE, 대상 = off 2~9 (8바이트)

 검증 벡터 : state=1 area=500 spread=-30 zone=1 seq=42
             55 AA 07 2A 01 F4 01 E2 FF 01 55 33
 (이 벡터는 CRC/바이트 정렬 시험용입니다. spread=-30 은 현재 프로토콜에서
  나오지 않는 값이지만, 음수 int16 인코딩을 확인하려고 그대로 둡니다.)
```

**STM32 → Pi (8바이트)**

```
 0-1 STX A5 5A | 2 LEN=3 | 3 SEQ(에코) | 4 FSM | 5 FLAGS | 6-7 CRC16
 FLAGS : bit0 = latched, bit1 = comm_ok
 CRC16 대상 = off 2~5 (4바이트)
```

`server.c` 의 `build_packet()` / `crc16()` 은 STM32 `My/ap/packet.c` 와 **바이트 단위로 일치**해야
합니다. 한쪽만 고치면 CRC 가 통과하지 못하고 링크가 **조용히** 죽습니다.

---

## 누수 로그 (MariaDB)

`server` 는 중계하면서 값을 `leakdb` 에 남깁니다. 목적은 **"어느 시간대에 누수가 많은가"** 집계입니다.
관련 파일은 `leak_db.c/.h`(서버에 링크) 와 `MariaDB/leakdb/`(스키마·리포트) 입니다.

### 준비 (최초 1회)

```bash
make deps                                 # 패키지 설치
sudo timedatectl set-timezone Asia/Seoul  # ★ 시간대 분석이라 필수
make db                                   # DB/계정/테이블/뷰 생성
make report                               # leak_report 빌드
make web                                  # (선택) leakGraph.php 를 /var/www/html 로 복사
```

> **예전에 DB 를 만들었다면 컬럼 하나를 지워야 합니다.** `leak_sample.rtt_ms` 는 더 이상
> 기록하지 않는데, `CREATE TABLE IF NOT EXISTS` 는 기존 테이블을 고치지 않습니다. 기본값이
> 없는 `NOT NULL` 컬럼이 남아 있으면 **INSERT 가 전부 실패**합니다(`make db` 를 다시 돌려도
> 안 없어집니다). 한 번만 실행하세요:
>
> ```bash
> mysql -u iot -ppwiot leakdb -e "ALTER TABLE leak_sample DROP COLUMN rtt_ms"
> ```
>
> 새로 만드는 DB 는 해당 없습니다.

타임존을 안 맞추면 UTC 로 저장되어 그래프 전체가 9시간 밀립니다. 이미 쌓인 뒤 바꿨다면
`UPDATE leak_sample SET ts = ts + INTERVAL 9 HOUR WHERE ts < '<바꾼 시각>'` 로 보정하세요
(`hh` 는 생성 컬럼이라 자동으로 따라옵니다).

### 테이블

| 테이블 | 언제 1행 | 용도 |
| --- | --- | --- |
| `leak_sample` | **1초마다** (+`state` 가 바뀐 프레임은 즉시) | 시간대별 **평균 누수량**, 누수 시간 비중 |
| `leak_event` | FSM/latch 가 **바뀐 순간만** | 시간대별 **발생 횟수·지속 시간** |
| `fsm_code` | 고정 7행 | FSM 코드 ↔ 이름 (`safety_fsm.h` 순서와 일치해야 함) |
| `leak_state_code` | 고정 5행 | Jetson 판정 단계 ↔ 이름 (`packet.h` 의 `PKT_STATE_*` 와 일치해야 함) |

> **집계할 때 주의**: `leak_sample.state` 는 Jetson 의 4단계라 `state = 1` 은 "누수 있음" 이 아니라 **SMALL_LEAK 하나**입니다. 누수 여부는 반드시 **`state BETWEEN 1 AND 3`** 으로 세세요 — `= 1` 로 세면 심한 누수(WARNING/DANGER)일수록 통계에서 빠지는 정반대 결과가 나옵니다. `4` 는 센서오류라 누수에서 제외합니다. 뷰(`v_leak_by_hour` 등)와 `leak_report` / `leakGraph.php` 는 이미 이 기준으로 되어 있습니다.

Jetson 이 초당 10프레임을 보내므로 전부 넣으면 하루 86만 행입니다. 그래서 `leak_sample` 은
**1초로 다운샘플링**하고(하루 8.6만 행 ≈ 10MB/월), 정작 중요한 전이 시점은 `leak_event` 가
따로 정확히 잡습니다. `leak_event.prev_dur_s` 는 직전 상태에 머문 시간(초)이라 누수 지속
시간을 샘플 개수로 추정하지 않고 바로 합산할 수 있습니다.

### 보는 방법

목적에 따라 셋 중 하나를 씁니다.

| 보고 싶은 것 | 방법 |
| --- | --- |
| 지금 오가는 값 | `./server --dblog` — 중계 로그와 DB 기록이 한 화면에 섞여 나옵니다 |
| **DB 에 실제로 들어간 행** (실시간) | `leak_tail` — 다른 터미널에서 `tail -f` 처럼 |
| 쌓인 것의 시간대별 집계 | `leak_report` — 표 + 막대 |

#### 실시간 — `leak_tail`

```bash
cd MariaDB/leakdb
make                 # leak_tail + leak_report 빌드
make tail            # 지금부터 새로 생기는 행만
make tail N=30       # 최근 30행 먼저 뿌리고 이어서
make tailev          # FSM 전이(leak_event)만

# 직접 실행
./leak_tail -n 50           # 최근 50행부터
./leak_tail -e              # 전이만    /  -s : 샘플만
./leak_tail -i 0.5          # 0.5초 주기 조회 (기본 1초, 하한 0.1초)
./leak_tail -n 100 -1       # 최근 100행만 찍고 종료 (follow 안 함)
./leak_tail -C              # 색 끄기 (파이프로 넘길 때는 자동으로 꺼집니다)
```

```
 T   time      state         area% sp zn  fsm         lat comm
 --  --------  ------------ ------ -- --  ----------  --- ----
 S   14:22:06  SMALL_LEAK     0.85  0  0  CAUTION       0    1
 *E  14:22:07  CAUTION   -> LEAK      (직전    7s)  area=  2.10% spread=1 zone=0  latch=0 comm=1
 S   14:22:07  WARNING        2.10  1  0  LEAK          0    1
 *E  14:22:08  LEAK      -> DANGER    (직전    1s)  area= 14.80% spread=1 zone=1  latch=1 comm=1
 S   14:22:08  DANGER        14.80  1  1  DANGER        1    1
```

- **읽기 전용**이라 server 를 방해하지 않습니다. server 를 띄운 터미널은 그대로 두고
  SSH 세션을 하나 더 열어 돌리는 용도입니다. 저장소 루트에서 `make tail` 로도 됩니다.
- 두 테이블을 각각 읽어 **시각 순으로 병합**해 찍습니다. 같은 초에 둘 다 있으면 전이(`*E`)가
  먼저 나옵니다 — 실제로 전이를 받은 다음 그 값이 이어지는 샘플 행에 실리기 때문입니다.
- 훑는 기준은 `ts` 가 아니라 **`id`** 입니다. `ts` 는 초 단위라 같은 초에 여러 행이 들어오면
  경계에서 빠뜨리거나 겹쳐 찍힙니다.
- 30초간 새 행이 없으면 그 사실을 알려줍니다(server 가 `--nodb` 로 떠 있거나 Jetson 이
  안 보내는 중). 화면이 멈춘 게 도구 탓인지 구분하려는 것입니다.
- `--dblog` 와 `leak_tail` 이 서로 다르면 **writer 스레드나 MariaDB 쪽 문제**입니다.
  `--dblog` 는 "넣으려는" 행이고 `leak_tail` 은 "들어간" 행이기 때문입니다.

#### 집계 — `leak_report`

```bash
cd MariaDB/leakdb
make show            # 전체 기간, 시간대별 표 + 막대
make show DAYS=7     # 최근 7일
make week DAYS=7     # 요일 x 시간대 히트맵까지
make peek            # 지금까지 쌓인 행 수와 마지막 기록 시각만 확인
make sql             # mysql 콘솔 접속 (leakdb)

# 직접 실행해도 동일
./leak_report -d 7 -w
```

```
 시간   샘플   일수   누수시간%   평균면적%   누수시평균%   최대%   발생  누적(초)  누수시간 비중
 14시   3600     3      12.40      0.612        4.935   7.220     6       412  ####################

 => 누수가 가장 잦은 시간대: 14시 (누수시간 비중 12.40%, 평균 면적 4.935%, 발생 6회)
```

SQL 로 직접 볼 때는 뷰 3개를 쓰면 됩니다.

```sql
mysql -u iot -ppwiot leakdb
SELECT * FROM v_leak_by_hour;      -- 시간대별 평균/비중 (샘플 기반)
SELECT * FROM v_event_by_hour;     -- 시간대별 발생 횟수/지속 시간 (전이 기반)
SELECT * FROM v_leak_by_dow_hour;  -- 요일 x 시간대
```

웹으로 보려면 `MariaDB/html/leakGraph.php` 를 `/var/www/html/` 에 복사하고
`http://<Pi주소>/leakGraph.php?days=7` 로 접속합니다(기존 `sensorGraph.php` 와 같은 방식).

### 설계상 알아둘 것

- **DB 는 안전 경로가 아닙니다.** 접속 실패·쿼리 실패·MariaDB 정지 어느 쪽이든 중계는 그대로
  돕니다. 실패하면 시작할 때 `[leakdb] 로깅 비활성` 한 줄만 찍고 넘어갑니다.
- **INSERT 는 별도 writer 스레드**가 합니다. `mysql_query()` 는 블로킹이라 `select()` 루프에서
  직접 부르면 DB 가 느려지는 순간 STM32 로 가는 **차단 명령이 같이 늦어집니다**. 메인 루프는
  큐에 넣기만 하고, 큐(64칸)가 차면 조용히 버립니다 — 통계 몇 줄보다 중계 지연 0 이 우선입니다.
- `ts` 는 `NOW()` 가 아니라 **사건이 일어난 시각을 Pi 에서 찍어** 넣습니다. 큐가 밀려도 시간대가
  틀어지지 않게 하기 위함입니다.
- `Ctrl+C` 로 끄면 큐에 남은 최대 64행(≈1분치 샘플)이 유실될 수 있습니다. 정상 종료 경로
  (시리얼 링크 끊김 등)에서는 `leakDbClose()` 가 큐를 비우고 끝냅니다.
- `fsm` 값의 의미(0=INIT … 6=COMM_TRIP)는 STM32 `safety_fsm.h` 의 열거 순서와 묶여 있습니다.
  펌웨어에서 상태를 추가하면 `fsm_code` 테이블도 같이 고쳐야 통계 라벨이 어긋나지 않습니다.

---

## 트러블슈팅

| 증상 | 확인 |
| --- | --- |
| `[server] 시리얼 열기 실패` | ① `sudo rfcomm bind 0 <MAC> 1` 했는지 ② `bluetoothctl` 에서 pair/trust 했는지(PIN 1234) ③ HC-06 에 전원이 들어와 LED 가 깜빡이는지 |
| `[server] 시리얼 링크 끊김(EOF)` | `sudo rfcomm release 0` → 다시 bind → 재실행 |
| `<-` 줄이 전혀 안 뜸 | `--dump` 로 확인. 아무것도 안 보이면 STM32 TX(PA9) 미연결 |
| `--dump` 에 무의미한 바이트가 쏟아짐 | 보드레이트 불일치 — HC-06 설정값과 `HW_UART_BAUD_LINK` 를 맞출 것 |
| `--dump` 에 `A5 5A ..` 8바이트가 보임 | 정상. 보드레이트 일치 |
| `[전송실패 ... errno=110]` | ETIMEDOUT — RFCOMM 링크가 붙어 있지 않음 |
| `[leakdb] 접속 실패` | `sudo systemctl status mariadb` / 계정·비번(`iot`/`pwiot`) 확인 |
| `[leakdb] 테이블 확인 실패` | `sudo mysql -u root < MariaDB/leakdb/schema.sql` 를 안 돌렸음 |
| `leak_report` 에 "데이터가 없습니다" | `--nodb` 로 띄웠거나, Jetson 이 아직 한 줄도 안 보냈음 |
| `leak_tail` 에 `... 30초간 새 행 없음` | server 가 `--nodb` 로 떠 있거나 Jetson 이 안 보내는 중. server 화면에 `-> STM32` 가 뜨는지 먼저 확인 |
| `--dblog` 에는 찍히는데 `leak_tail` 에는 안 나옴 | INSERT 가 실패하는 중. server 화면의 `[leakdb] 쿼리 실패` 와 종료 시 `큐 적재 N행 / INSERT 성공 N행` 대조 |
| `[leakdb] 쿼리 실패: Field 'rtt_ms' doesn't have a default value` | 예전 스키마가 남아 있음 — `ALTER TABLE leak_sample DROP COLUMN rtt_ms` |
| 그래프가 9시간 밀림 | Pi 타임존이 UTC — `sudo timedatectl set-timezone Asia/Seoul` |
| `[leakdb] 큐 넘침으로 버린 행` | DB 가 느림(SD 카드 I/O). 샘플 주기를 늘리거나 원인 확인. `--dblog` 로 보면 버린 줄에 `[큐 넘침 — 버림]` 이 붙습니다 |

더 자세한 시스템 구조·FSM 동작·STM32 빌드는 저장소 루트의 **`README_구조.md`** 를 보세요.
