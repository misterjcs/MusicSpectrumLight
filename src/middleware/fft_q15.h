#ifndef FFT_Q15_H
#define FFT_Q15_H

#include <stdint.h>

void fft_q15_compute(const int16_t *pcm, uint16_t n,
                     uint16_t *mag, uint16_t mag_len);
void fft_q15_to_bands(const uint16_t *mag, uint16_t mag_len,
                      uint16_t *bands, uint16_t band_count);
/* 把 .ramfunc 热代码从 Flash 拷贝到 SRAM, app_init 中调用一次 */
void fft_q15_ram_init(void);

/* 任意 [lo, hi) bin 区间平均值 x 粉噪补偿(供单柱频谱2 使用人声频段) */
uint16_t fft_q15_range_avg(const uint16_t *mag, uint16_t mag_len,
                           uint16_t lo, uint16_t hi, uint8_t pink_pct);

#endif
