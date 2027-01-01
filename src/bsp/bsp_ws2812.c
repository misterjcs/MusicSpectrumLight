/* bsp_ws2812.c — SPI1_MOSI(PA7) + DMA1_Channel3 驱动 WS2812
 *
 * 参照 ESP32-C3 小智AI (led_strip_new_rmt_device + LED_MODEL_WS2812 +
 * LED_STRIP_COLOR_COMPONENT_FMT_GRB + resolution_hz=10MHz) 的波形：
 *   每个码元先高后低，帧间空闲恒低，GRB 字节序。
 *
 * F103 SPI1: PA7 = SPI1_MOSI（默认引脚，无需重映射），PCLK2=72MHz，
 *   BR[2:0]=011(/8) -> SCK=9MHz -> 每个 SPI bit = 0.1111us。
 *   每个 WS2812 bit 用 12 个 SPI bit (1.3333us, 先高后低):
 *     0码 = 111100000000b (高0.444us, 低0.889us)
 *     1码 = 111111110000b (高0.889us, 低0.444us)
 *   帧尾 72 字节 0x00 -> 低电平 64us (>50us 复位锁存)
 *   SPI1_TX -> DMA1_Channel3，与 I2S2_RX(DMA1_Channel4) 无冲突。
 */
#include <stddef.h>
#include "stm32f1xx.h"
#include "board_config.h"
#include "bsp_ws2812.h"

#define DMA_CH3_CLEAR_ALL  (DMA_IFCR_CGIF3 | DMA_IFCR_CTCIF3 | \
                            DMA_IFCR_CHTIF3 | DMA_IFCR_CTEIF3)

/* PL=VeryHigh | MSIZE=8bit | PSIZE=8bit | MINC | Mem->Periph | TCIE
 * 注意: 必须是 8bit/8bit(PSIZE=MSIZE=00), 之前沿用 PWM 版的 16bit 配置
 * 会让 DMA 按半字步进, 只发出 s_spi 的偶数下标字节且越界读 2 倍长度。 */
/* PL 用中优先级(而非 VeryHigh): DMA 同等优先级时通道号小者(Ch3)先于 Ch4,
 * 若 Ch3 也用 VeryHigh, 2.7ms 连续发送期间会把 I2S RX(Ch4) 请求压住,
 * 造成 SPI2 接收溢出/丢样; 让 Ch4(VeryHigh) 真正优先, Ch3 降到 Medium。 */
#define DMA_CH3_TX_CONF    (DMA_CCR_PL_0 | DMA_CCR_MINC | DMA_CCR_DIR | DMA_CCR_TCIE)

static volatile bool s_busy = false;

bool bsp_ws2812_init(void)
{
    RCC->APB2ENR |= RCC_APB2ENR_SPI1EN;

    DMA1_Channel3->CCR &= ~DMA_CCR_EN;
    DMA1->IFCR = DMA_CH3_CLEAR_ALL;

    /* SPI1 主模式, CPOL=0/CPHA=0, 8bit, MSB first, BR=/8 -> 9MHz
     * SSM=1/SSI=1 软件 NSS: 否则 NSS(PA4) 悬空可能触发 MODF 清 MSTR/SPE */
    SPI1->CR1 = 0U;
    SPI1->CR2 = 0U;
    SPI1->CR1 = SPI_CR1_MSTR | SPI_CR1_SSM | SPI_CR1_SSI |
                SPI_CR1_BR_1 | SPI_CR1_SPE;
    /* 先送一字节 0, 令 MOSI 空闲为低（复位态） */
    while ((SPI1->SR & SPI_SR_TXE) == 0U) { }
    SPI1->DR = 0U;
    while ((SPI1->SR & SPI_SR_BSY) != 0U) { }
    (void)SPI1->DR;

    DMA1_Channel3->CPAR  = (uint32_t)&SPI1->DR;
    DMA1_Channel3->CMAR  = 0UL;
    DMA1_Channel3->CNDTR = 0U;
    SPI1->CR2 = SPI_CR2_TXDMAEN;

    NVIC_SetPriority(DMA1_Channel3_IRQn, 2U);
    NVIC_EnableIRQ(DMA1_Channel3_IRQn);
    s_busy = false;
    return true;
}

bool bsp_ws2812_start(const uint8_t *spi_buf, uint16_t len)
{
    if ((spi_buf == NULL) || (len == 0U) || s_busy) {
        return false;
    }
    DMA1_Channel3->CCR &= ~DMA_CCR_EN;
    DMA1->IFCR = DMA_CH3_CLEAR_ALL;
    while ((SPI1->SR & SPI_SR_BSY) != 0U) { }

    DMA1_Channel3->CPAR  = (uint32_t)&SPI1->DR;
    DMA1_Channel3->CMAR  = (uint32_t)spi_buf;
    DMA1_Channel3->CNDTR = (uint32_t)len;
    DMA1_Channel3->CCR   = DMA_CH3_TX_CONF;
    DMA1_Channel3->CCR  |= DMA_CCR_EN;
    s_busy = true;
    return true;
}

bool bsp_ws2812_is_busy(void)
{
    return s_busy;
}

void DMA1_Channel3_IRQHandler(void)
{
    if ((DMA1->ISR & DMA_ISR_TCIF3) != 0U) {
        DMA1->IFCR = DMA_IFCR_CTCIF3;
        DMA1_Channel3->CCR &= ~DMA_CCR_EN;
        while ((SPI1->SR & SPI_SR_BSY) != 0U) { }
        /* 帧尾 0x00 已令 MOSI 保持低电平复位 */
        s_busy = false;
    }
}
