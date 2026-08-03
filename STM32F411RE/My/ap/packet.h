#ifndef __AP_PACKET_H__
#define __AP_PACKET_H__

#include "hw.h"

/* =============================================================================
 *  Pi <-> STM32 링크 프로토콜
 *
 *  이 파일의 레이아웃은 host 저장소(raspberry_code/server.c, stm_client.c)의
 *  build_packet() / feed_telemetry() 와 **바이트 단위로 일치**해야 한다.
 *  한쪽만 고치면 CRC 가 통과하지 못하고 링크가 조용히 죽는다.
 *
 *  [수신] Pi -> STM32  12바이트 명령 (Little-endian)
 *    off 0-1  STX     0x55 0xAA
 *    off 2    LEN     7            (STX/CRC 를 뺀 페이로드 길이)
 *    off 3    SEQ     0~255 순환   (텔레메트리로 그대로 되돌려 보낸다 — Pi 가
 *                                  "STM32 가 어디까지 받았는지" 확인하는 용도)
 *    off 4    STATE   Jetson 판정 단계 0 NORMAL / 1 SMALL_LEAK / 2 WARNING / 3 DANGER
 *    off 5-6  AREA    int16, 누출 면적 0.01% 단위 (500 = 5.00%)
 *    off 7-8  SPREAD  int16, 확산 확정 플래그 0/1 (Jetson analyzer 의 spreading)
 *    off 9    ZONE    충전 단자 침범 0/1
 *    off 10-11 CRC16  off 2~9 (8바이트) 대상, CRC16-CCITT-FALSE, LE
 *
 *    검증 벡터 : state=1, area=500, spread=-30, zone=1, seq=42
 *                55 AA 07 2A 01 F4 01 E2 FF 01 55 33
 *
 *  [송신] STM32 -> Pi  8바이트 텔레메트리
 *    off 0-1  STX     0xA5 0x5A
 *    off 2    LEN     3
 *    off 3    SEQ     마지막으로 수신한 명령의 SEQ 를 그대로 에코
 *    off 4    FSM     safety_fsm 의 현재 상태 (fsm_state_t)
 *    off 5    FLAGS   bit0 = latched, bit1 = comm_ok
 *    off 6-7  CRC16   off 2~5 (4바이트) 대상, LE
 * ========================================================================== */

/* 수신 프레임 크기 (host 와 동일) */
#define PKT_CMD_SIZE            12u
#define PKT_TLM_SIZE            8u

/* -----------------------------------------------------------------------------
 *  STATE 필드 값
 *
 *  Jetson 의 판정 단계를 그대로 실어 나른다. 원본은
 *  `UNet-main/Jetson Nano/leakguard/tcp_client.py` 의 LEVEL_TO_STATE 이고
 *  Pi(server.c)는 이 값을 해석하지 않고 그대로 중계한다.
 *  값을 바꾸면 Jetson 쪽 LEVEL_TO_STATE 도 같이 고쳐야 한다.
 * -------------------------------------------------------------------------- */
#define PKT_STATE_NORMAL        0u  /* 누출 없음                        */
#define PKT_STATE_SMALL_LEAK    1u  /* 미량 누출 (leak_detect_ratio 이상) */
#define PKT_STATE_WARNING       2u  /* 경고     (warning_ratio 이상)     */
#define PKT_STATE_DANGER        3u  /* 위험     (danger_ratio 이상/단자 침범) */
#define PKT_STATE_SENSOR_ERR    4u  /* 영상측 자기 고장 보고 (Jetson 미사용, 예약) */

/* 텔레메트리 FLAGS 비트 */
#define PKT_FLAG_LATCHED        (1u << 0)
#define PKT_FLAG_COMM_OK        (1u << 1)

typedef struct {
    uint8_t seq;
    uint8_t state;      /* PKT_STATE_*        */
    int16_t area;       /* 0.01% 단위          */
    int16_t spread;     /* 확산 확정 0/1       */
    uint8_t zone;       /* 0 / 1               */
} packet_cmd_t;

void                packetInit(void);

/*
 * 링버퍼에 쌓인 바이트를 전부 파싱한다.
 * 슬롯(10ms/100ms)에 묶지 않고 **매 루프** 호출한다 — 수신 지연을 최소화해야
 * 누출 보고 후 100ms 안에 차단할 수 있다.
 * 반환 : 이번 호출에서 유효 프레임을 1개 이상 받았으면 true
 */
bool                packetUpdate(void);

/* 마지막으로 CRC 검증에 통과한 명령. NULL 을 반환하지 않는다.
   수신 이력이 없으면 0 으로 채워진 구조체를 가리킨다. */
const packet_cmd_t *packetGetLast(void);

uint32_t            packetGetLastRxTime(void);   /* millis() 기준 수신 시각 */
uint32_t            packetGetRxCount(void);      /* 유효 프레임 누계 (0 = 미수신) */
uint32_t            packetGetCrcErrCount(void);  /* CRC 불일치 누계 (링크 품질 진단) */

/* 8바이트 텔레메트리 송신. SEQ 는 마지막 수신 명령의 것을 내부에서 에코한다.
   blocking 이지만 8바이트(~0.7ms)이고 100ms 로그 슬롯에서만 호출한다. */
void                packetSendTelemetry(uint8_t fsm_state, uint8_t flags);

/* CRC16-CCITT-FALSE (poly 0x1021, init 0xFFFF, no reflect, no final xor).
   host 의 crc16() 과 동일. 진단/시험용으로 공개한다. */
uint16_t            packetCrc16(const uint8_t *p_data, uint16_t length);

#endif /* __AP_PACKET_H__ */
