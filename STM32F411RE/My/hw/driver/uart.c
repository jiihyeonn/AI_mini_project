#include "uart.h"

typedef struct {
    UART_HandleTypeDef *p_huart;
    bool               is_open;

    uint8_t            rx_byte;                         /* HAL 1바이트 수신 슬롯 */
    uint8_t            rx_buf[HW_UART_RX_BUF_LEN];

    /*
     * head 는 ISR 이 쓰고 메인 루프가 읽는다.
     * volatile 이 없으면 컴파일러가 head 를 레지스터에 캐싱해버려
     * 메인 루프가 영원히 갱신을 못 본다. (최적화 -O2 에서 실제로 발생)
     */
    volatile uint16_t  rx_head;
    volatile uint16_t  rx_tail;
    volatile uint32_t  rx_ovf_cnt;
} uart_tbl_t;

static uart_tbl_t uart_tbl[HW_UART_MAX_CH];

/* 채널별 보드레이트. 인덱스는 HW_UART_CH_* 와 일치해야 한다.
   값 자체는 hw_def.h 에만 둔다 — 드라이버 .c 에 상수를 직접 쓰지 않는다. */
static const uint32_t uart_baud[HW_UART_MAX_CH] = {
    HW_UART_BAUD_DEBUG,     /* HW_UART_CH_DEBUG */
    HW_UART_BAUD_LINK,      /* HW_UART_CH_LINK  */
};

bool uartInit(void)
{
    uint8_t ch;
    bool    ret = true;

    memset(uart_tbl, 0, sizeof(uart_tbl));

    uart_tbl[HW_UART_CH_DEBUG].p_huart = &huart2;
    uart_tbl[HW_UART_CH_LINK ].p_huart = &huart1;

    for (ch = 0; ch < HW_UART_MAX_CH; ch++) {
        if (uartOpen(ch, uart_baud[ch]) == false) {
            ret = false;
        }
    }
    return ret;
}

bool uartOpen(uint8_t ch, uint32_t baudrate)
{
    uart_tbl_t *p;

    if (ch >= HW_UART_MAX_CH) { return false; }
    p = &uart_tbl[ch];

    if (p->p_huart->Init.BaudRate != baudrate) {
        p->p_huart->Init.BaudRate = baudrate;

        if (HAL_UART_DeInit(p->p_huart) != HAL_OK) { return false; }
        if (HAL_UART_Init(p->p_huart)   != HAL_OK) { return false; }
    }

    p->rx_head    = 0u;
    p->rx_tail    = 0u;
    p->rx_ovf_cnt = 0u;
    p->is_open    = true;

    /* 1바이트 인터럽트 수신 무장. 콜백에서 계속 재무장한다. */
    if (HAL_UART_Receive_IT(p->p_huart, &p->rx_byte, 1) != HAL_OK) {
        p->is_open = false;
        return false;
    }
    return true;
}

bool uartClose(uint8_t ch)
{
    if (ch >= HW_UART_MAX_CH) { return false; }
    uart_tbl[ch].is_open = false;
    return true;
}

uint32_t uartAvailable(uint8_t ch)
{
    uart_tbl_t *p;

    if (ch >= HW_UART_MAX_CH) { return 0u; }
    p = &uart_tbl[ch];

    /* 버퍼 길이가 2의 거듭제곱이라 마스킹만으로 wrap 처리가 된다.
       나눗셈(%) 을 쓰면 Cortex-M4 에서 수십 사이클을 낭비한다. */
    return (uint32_t)((p->rx_head - p->rx_tail) & (HW_UART_RX_BUF_LEN - 1u));
}

uint8_t uartRead(uint8_t ch)
{
    uart_tbl_t *p;
    uint8_t     ret;

    if (uartAvailable(ch) == 0u) { return 0u; }
    p = &uart_tbl[ch];

    ret        = p->rx_buf[p->rx_tail];
    p->rx_tail = (uint16_t)((p->rx_tail + 1u) & (HW_UART_RX_BUF_LEN - 1u));

    return ret;
}

uint32_t uartWrite(uint8_t ch, uint8_t *p_data, uint32_t length)
{
    uart_tbl_t *p;

    if ((ch >= HW_UART_MAX_CH) || (p_data == NULL)) { return 0u; }
    p = &uart_tbl[ch];
    if (p->is_open == false) { return 0u; }

    /* 블로킹 전송이다. 안전 판정 경로(FSM)에서는 호출하지 말 것.
       115200bps 에서 40바이트면 약 3.5ms 를 통째로 잡아먹는다. */
    if (HAL_UART_Transmit(p->p_huart, p_data, (uint16_t)length,
                          HW_UART_TX_TIMEOUT) != HAL_OK) {
        return 0u;
    }
    return length;
}

uint32_t uartPrintf(uint8_t ch, const char *fmt, ...)
{
    char    buf[128];
    int     len;
    va_list args;

    va_start(args, fmt);
    len = vsnprintf(buf, sizeof(buf), fmt, args);
    va_end(args);

    if (len <= 0) { return 0u; }
    if (len > (int)sizeof(buf)) { len = (int)sizeof(buf); }

    return uartWrite(ch, (uint8_t *)buf, (uint32_t)len);
}

uint32_t uartGetOverflowCount(uint8_t ch)
{
    return (ch < HW_UART_MAX_CH) ? uart_tbl[ch].rx_ovf_cnt : 0u;
}

/* ==================================================================
 *  ISR 콜백
 *  하는 일은 링버퍼 push 와 재무장뿐이다. 파싱은 절대 여기서 하지 않는다.
 * ================================================================== */
void HAL_UART_RxCpltCallback(UART_HandleTypeDef *huart)
{
    uint8_t  ch;
    uint16_t next;

    for (ch = 0; ch < HW_UART_MAX_CH; ch++) {
        uart_tbl_t *p = &uart_tbl[ch];

        if ((p->is_open == false) || (p->p_huart->Instance != huart->Instance)) {
            continue;
        }

        next = (uint16_t)((p->rx_head + 1u) & (HW_UART_RX_BUF_LEN - 1u));

        if (next != p->rx_tail) {
            p->rx_buf[p->rx_head] = p->rx_byte;
            p->rx_head            = next;
        } else {
            p->rx_ovf_cnt++;    /* 가득 참 : 새 바이트를 버린다.
                                   파서가 다음 STX 에서 재동기화한다. */
        }

        (void)HAL_UART_Receive_IT(p->p_huart, &p->rx_byte, 1);
        break;
    }
}

/*
 * 이 콜백이 없으면 통신이 영구히 죽는다.
 * Overrun(ORE) 이 한 번이라도 발생하면 HAL 은 수신 상태를 READY 로
 * 되돌리고 멈춰버린다. 재무장해주지 않으면 그 순간부터 바이트가
 * 단 하나도 안 들어온다. 무선 링크에서 특히 자주 밟는다.
 */
void HAL_UART_ErrorCallback(UART_HandleTypeDef *huart)
{
    uint8_t ch;

    for (ch = 0; ch < HW_UART_MAX_CH; ch++) {
        uart_tbl_t *p = &uart_tbl[ch];

        if ((p->is_open == false) || (p->p_huart->Instance != huart->Instance)) {
            continue;
        }

        __HAL_UART_CLEAR_OREFLAG(p->p_huart);
        __HAL_UART_CLEAR_NEFLAG(p->p_huart);
        __HAL_UART_CLEAR_FEFLAG(p->p_huart);

        (void)HAL_UART_Receive_IT(p->p_huart, &p->rx_byte, 1);
        break;
    }
}
