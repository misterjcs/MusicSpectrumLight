/* bsp_uart.c — USART1 TX 非阻塞发送 (PA9, 115200-8N1) */
#include <stddef.h>
#include "stm32f1xx.h"
#include "board_config.h"
#include "bsp_uart.h"

#define TX_BUF_SIZE CFG_LOG_TX_BUF_SIZE

static uint8_t  s_tx_buf[TX_BUF_SIZE];
static volatile uint16_t s_tx_head = 0U;
static volatile uint16_t s_tx_tail = 0U;
static volatile bool s_tx_busy = false;

bool bsp_uart_init(void)
{
    s_tx_head = 0U;
    s_tx_tail = 0U;
    s_tx_busy = false;

    USART1->CR1 = 0U;
    USART1->CR2 = 0U;
    USART1->CR3 = 0U;
    USART1->BRR = (uint16_t)(CFG_SYSCLK_HZ / CFG_UART_BAUD);
    USART1->CR1 = USART_CR1_UE | USART_CR1_TE | USART_CR1_TXEIE;

    NVIC_SetPriority(USART1_IRQn, 4U);
    NVIC_EnableIRQ(USART1_IRQn);
    return true;
}

uint16_t bsp_uart_write(const uint8_t *data, uint16_t len)
{
    if ((data == NULL) || (len == 0U)) {
        return 0U;
    }
    uint16_t written = 0U;
    __disable_irq();
    while (written < len) {
        uint16_t next = (uint16_t)((s_tx_head + 1U) & (TX_BUF_SIZE - 1U));
        if (next == s_tx_tail) {
            break;    /* 缓冲满, 丢弃剩余日志 */
        }
        s_tx_buf[s_tx_head] = data[written++];
        s_tx_head = next;
    }
    if (written > 0U) {
        s_tx_busy = true;
        USART1->CR1 |= USART_CR1_TXEIE;
    }
    __enable_irq();
    return written;
}

void USART1_IRQHandler(void)
{
    if ((USART1->SR & USART_SR_TXE) != 0U) {
        if (s_tx_head == s_tx_tail) {
            USART1->CR1 &= ~USART_CR1_TXEIE;
            s_tx_busy = false;
            return;
        }
        USART1->DR = s_tx_buf[s_tx_tail];
        s_tx_tail = (uint16_t)((s_tx_tail + 1U) & (TX_BUF_SIZE - 1U));
    }
}
