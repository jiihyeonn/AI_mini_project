#include "packet.h"

/* ---------------------------- 프레임 상수 ---------------------------- */
#define PKT_STX0            0x55u
#define PKT_STX1            0xAAu
#define PKT_CMD_LEN         7u          /* off 2 의 LEN 필드 기대값 */

#define TLM_STX0            0xA5u
#define TLM_STX1            0x5Au
#define TLM_LEN             3u

/* 한 번의 packetUpdate() 에서 처리할 최대 바이트 수.
   링버퍼가 가득 찬 상태(256B)로 들어와도 메인 루프가 한 번에 오래 잡히지
   않도록 상한을 둔다. 남은 바이트는 다음 루프에서 이어서 처리한다. */
#define PKT_PARSE_BUDGET    64u

/* ---------------------------- 내부 상태 ------------------------------ */
static packet_cmd_t s_last;                 /* 마지막 유효 명령 */
static uint32_t     s_last_ms;              /* 그 수신 시각 (millis) */
static uint32_t     s_rx_cnt;
static uint32_t     s_crc_err_cnt;

static uint8_t      s_buf[PKT_CMD_SIZE];    /* 조립 중인 프레임 */
static uint8_t      s_idx;                  /* 다음에 채울 위치 */

/* ==================================================================
 *  CRC16-CCITT-FALSE
 *  테이블(512B) 대신 비트 연산으로 계산한다. 12바이트 프레임 기준
 *  96회 루프 = 84MHz 에서 수 us 수준이라 테이블을 둘 이유가 없다.
 * ================================================================== */
uint16_t packetCrc16(const uint8_t *p_data, uint16_t length)
{
    uint16_t crc = 0xFFFFu;
    uint16_t i;
    uint8_t  b;

    for (i = 0u; i < length; i++) {
        crc ^= (uint16_t)((uint16_t)p_data[i] << 8);

        for (b = 0u; b < 8u; b++) {
            crc = (crc & 0x8000u) ? (uint16_t)((crc << 1) ^ 0x1021u)
                                  : (uint16_t)(crc << 1);
        }
    }
    return crc;
}

void packetInit(void)
{
    memset(&s_last, 0, sizeof(s_last));

    s_last_ms     = 0u;
    s_rx_cnt      = 0u;
    s_crc_err_cnt = 0u;
    s_idx         = 0u;
}

/* ------------------------------------------------------------------
 *  프레임 재동기화
 *  깨진 바이트를 만났을 때 그 바이트 자체가 새 STX0 일 수 있다.
 *  무조건 idx=0 으로 되돌리면 그 프레임을 통째로 놓치므로,
 *  0x55 면 프레임의 첫 바이트로 채택하고 다시 시작한다.
 *
 *  최악의 경우(페이로드 안에 55 AA 07 이 우연히 들어와 위장 헤더가 되는
 *  경우)에도 그 위장 프레임 12바이트를 소비하면서 CRC 로 걸러지고,
 *  바로 다음 프레임에서 정렬이 복구된다. 즉 손실은 최대 1프레임(100ms)
 *  이고 COMM_WARN 임계(500ms) 안에 충분히 들어온다.
 * ---------------------------------------------------------------- */
static void packetResync(uint8_t b)
{
    if (b == PKT_STX0) {
        s_buf[0] = b;
        s_idx    = 1u;
    } else {
        s_idx = 0u;
    }
}

/* 완성된 12바이트를 검증하고 s_last 에 반영. 성공 시 true */
static bool packetAccept(void)
{
    uint16_t calc;
    uint16_t rx;

    /* CRC 대상은 STX 를 뺀 off 2~9 (LEN..ZONE) 8바이트 */
    calc = packetCrc16(&s_buf[2], 8u);
    rx   = (uint16_t)s_buf[10] | (uint16_t)((uint16_t)s_buf[11] << 8);

    if (calc != rx) {
        s_crc_err_cnt++;
        return false;
    }

    s_last.seq    = s_buf[3];
    s_last.state  = s_buf[4];
    s_last.area   = (int16_t)((uint16_t)s_buf[5] | ((uint16_t)s_buf[6] << 8));
    s_last.spread = (int16_t)((uint16_t)s_buf[7] | ((uint16_t)s_buf[8] << 8));
    s_last.zone   = (s_buf[9] != 0u) ? 1u : 0u;

    /*
     * 수신 시각은 FSM 의 통신 타임아웃 판정 기준이 된다.
     * CRC 를 통과한 프레임에서만 갱신한다. 깨진 바이트로 타임아웃이
     * 리셋되면 "쓰레기 수신 = 통신 정상" 이 되어버린다.
     */
    s_last_ms = millis();
    s_rx_cnt++;

    return true;
}

bool packetUpdate(void)
{
    uint32_t budget = PKT_PARSE_BUDGET;
    bool     got    = false;
    uint8_t  b;

    while ((budget > 0u) && (uartAvailable(HW_UART_CH_LINK) > 0u)) {
        budget--;
        b = uartRead(HW_UART_CH_LINK);

        switch (s_idx) {
        case 0u:                                /* STX0 대기 */
            if (b == PKT_STX0) { s_buf[s_idx++] = b; }
            break;

        case 1u:                                /* STX1 */
            if (b == PKT_STX1) { s_buf[s_idx++] = b; }
            else               { packetResync(b); }
            break;

        case 2u:                                /* LEN : 여기서 한 번 더 거른다 */
            if (b == PKT_CMD_LEN) { s_buf[s_idx++] = b; }
            else                  { packetResync(b); }
            break;

        default:                                /* 페이로드 + CRC */
            s_buf[s_idx++] = b;

            if (s_idx >= PKT_CMD_SIZE) {
                s_idx = 0u;
                if (packetAccept() == true) { got = true; }
            }
            break;
        }
    }

    return got;
}

const packet_cmd_t *packetGetLast(void)     { return &s_last; }
uint32_t packetGetLastRxTime(void)          { return s_last_ms; }
uint32_t packetGetRxCount(void)             { return s_rx_cnt; }
uint32_t packetGetCrcErrCount(void)         { return s_crc_err_cnt; }

/* ==================================================================
 *  텔레메트리 송신 (STM32 -> Pi)
 *  SEQ 를 에코하는 이유 : Pi 가 "STM32 가 어디까지 받았는지" 를 알 수 있다.
 *  에코 값이 Pi 가 보낸 SEQ 를 따라오지 않으면 Pi->STM32 방향이 막힌 것이다.
 * ================================================================== */
void packetSendTelemetry(uint8_t fsm_state, uint8_t flags)
{
    uint8_t  buf[PKT_TLM_SIZE];
    uint16_t crc;

    buf[0] = TLM_STX0;
    buf[1] = TLM_STX1;
    buf[2] = TLM_LEN;
    buf[3] = s_last.seq;        /* 마지막 수신 명령의 SEQ 에코 */
    buf[4] = fsm_state;
    buf[5] = flags;

    crc    = packetCrc16(&buf[2], 4u);
    buf[6] = (uint8_t)(crc & 0xFFu);
    buf[7] = (uint8_t)(crc >> 8);

    (void)uartWrite(HW_UART_CH_LINK, buf, PKT_TLM_SIZE);
}
