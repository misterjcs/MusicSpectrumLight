#ifndef APP_SPECTRUM_H
#define APP_SPECTRUM_H

#include <stdint.h>
#include <stdbool.h>
#include "ws2812.h"

void app_spectrum_init(void);
/* 频谱1: 返回 true 表示本次产生了新的显示内容(新瀑布行 / 配色或亮度档变化), 需要刷新灯带 */
bool app_spectrum_update(const uint16_t *bands, uint16_t band_count,
                         ws2812_palette_t palette, uint32_t now_ms,
                         uint8_t brightness_pct);

/* 响度模式: 时域 RMS 单柱音量表(免 FFT, 与旧单柱算法/渲染一致) */
void app_spectrum_bar_init(void);
void app_spectrum_bar_update(uint16_t raw, ws2812_palette_t palette,
                             uint32_t now_ms, uint8_t brightness_pct);

/* 频谱2: 6 根分频段能量柱(每根独立套用单柱算法, 各自一个 FFT 频段) */
void app_spectrum_columns_update(const uint16_t *bands, uint16_t band_count,
                                 ws2812_palette_t palette,
                                 uint32_t now_ms, uint8_t brightness_pct);

/* 频谱3: 6 频段重力球 (Gravfreq) */
void app_spectrum_grav_init(void);
void app_spectrum_grav_update(const uint16_t *bands, uint16_t band_count,
                              ws2812_palette_t palette, uint32_t now_ms,
                              uint8_t brightness_pct);

#endif
