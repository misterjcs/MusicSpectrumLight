#ifndef BSP_WS2812_H
#define BSP_WS2812_H

#include <stdbool.h>
#include <stdint.h>

/* SPI1_MOSI(PA7) + DMA1_Channel3 输出 WS2812 一线归零码
 * 波形对照 ESP32-C3 小智AI 的 led_strip(RMT, 10MHz, WS2812, GRB):
 *   SPI1 = PCLK2/8 = 9MHz -> 1 SPI bit = 0.1111us
 *   每 WS2812 bit 用 12 个 SPI bit (1.3333us, 先高后低):
 *     0 码 = 111100000000b -> 高 0.444us / 低 0.889us
 *     1 码 = 111111110000b -> 高 0.889us / 低 0.444us
 *   帧尾 72 字节 0x00 -> 低电平 64us 复位锁存
 */
bool bsp_ws2812_init(void);
bool bsp_ws2812_start(const uint8_t *spi_buf, uint16_t len);
bool bsp_ws2812_is_busy(void);

#endif
