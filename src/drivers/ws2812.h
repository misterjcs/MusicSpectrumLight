#ifndef WS2812_H
#define WS2812_H

#include <stdbool.h>
#include <stdint.h>

typedef enum {
    PALETTE_WARM = 0,
    PALETTE_NEUTRAL,
    PALETTE_COOL,
    PALETTE_RAINBOW,
    PALETTE_MACARON,
    PALETTE_DOPAMINE,
    PALETTE_COUNT
} ws2812_palette_t;

void ws2812_init(void);
void ws2812_set_phase_offset(uint8_t zero_bits);
void ws2812_clear(void);
void ws2812_set_pixel(uint16_t idx, uint8_t r, uint8_t g, uint8_t b);
void ws2812_palette_rgb(ws2812_palette_t palette, uint8_t *r, uint8_t *g, uint8_t *b);
bool ws2812_palette_is_colorful(ws2812_palette_t palette);
void ws2812_palette_color(ws2812_palette_t palette, uint16_t pos, uint16_t total,
                          uint16_t phase_deg, uint8_t *r, uint8_t *g, uint8_t *b);
void ws2812_hsv_rgb(uint16_t hue, uint8_t *r, uint8_t *g, uint8_t *b);
bool ws2812_is_busy(void);
bool ws2812_refresh(uint8_t brightness_pct);
/* 反查 gamma 表: 输入期望的视觉亮度等级(0..255), 返回写入像素的原始值,
 * 使 ws2812_refresh 做 gamma8 后实际发光亮度近似线性等于 level。 */
uint8_t ws2812_gamma_encode(uint8_t level);

#endif
