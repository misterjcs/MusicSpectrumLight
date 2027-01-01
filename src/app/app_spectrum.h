#ifndef APP_SPECTRUM_H
#define APP_SPECTRUM_H

#include <stdint.h>
#include "ws2812.h"

void app_spectrum_init(void);
void app_spectrum_update(const uint16_t *bands, uint16_t band_count,
                         ws2812_palette_t palette, uint32_t now_ms,
                         uint8_t brightness_pct);

/* 频谱2: 单频段 16 级能量柱(全频段平均, 各风格音乐普适) */
void app_spectrum_bar_init(void);
void app_spectrum_bar_update(uint16_t raw, ws2812_palette_t palette,
                             uint32_t now_ms, uint8_t brightness_pct);

/* 频谱3: 6 频段重力球 (Gravfreq) */
void app_spectrum_grav_init(void);
void app_spectrum_grav_update(const uint16_t *bands, uint16_t band_count,
                              ws2812_palette_t palette, uint32_t now_ms,
                              uint8_t brightness_pct);

#endif
