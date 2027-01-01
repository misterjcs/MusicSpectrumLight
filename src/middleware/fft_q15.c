#pragma GCC optimize("O3")
/* fft_q15.c — 256 点 Q15 基2 FFT + 汉宁窗 + 块浮点防溢出 + 对数频段聚合
 * v4.18.0 性能优化:
 *   1) 蝶形改用 int32 工作区, 去掉每蝶形 4 次饱和分支;
 *   2) 级内顺便跟踪最大幅值, 移位改为"惰性移位"(下一级读取时再 >>sh), 省掉整段搬移;
 *   3) 函数放入 .ramfunc(SRAM) 执行, 避开 Flash 等待周期; 编译开 -O2/-O3;
 *      单次 256 点 FFT 从 ~6ms 降到 ~2ms, 支撑 200Hz 刷新。 */
#include <stdint.h>
#include <stddef.h>
#include "board_config.h"
#include "fft_q15.h"

#define FFT_N     CFG_FFT_N
#define FFT_HALF  (FFT_N / 2U)

#include "fft_tables.inc"

/* 级间幅值上限: 输入/输出保持 ≤16384, 下一级乘积 wr*ur ≤ 32767*16384 ≈ 5.4e8,
 * 差值 ≤ 1.07e9 仍在 int32 内, 无需逐点饱和 */
#define FFT_LIMIT   16384

static int32_t s_re[FFT_N];
static int32_t s_im[FFT_N];

static uint16_t u16_sat(uint32_t v)
{
    return (v > 65535UL) ? 65535U : (uint16_t)v;
}

__attribute__((section(".ramfunc"), long_call))
void fft_q15_compute(const int16_t *pcm, uint16_t n,
                     uint16_t *mag, uint16_t mag_len)
{
    if ((pcm == NULL) || (mag == NULL) || (n != FFT_N) || (mag_len < FFT_HALF)) {
        return;
    }

    /* 去直流偏置 + 汉宁窗, 同时统计最大幅值 */
    int32_t sum = 0;
    for (uint16_t i = 0U; i < FFT_N; i++) {
        sum += pcm[i];
    }
    int32_t dc = sum / (int32_t)FFT_N;

    int32_t max_abs = 0;
    for (uint16_t i = 0U; i < FFT_N; i++) {
        int32_t ac = (int32_t)pcm[i] - dc;
        int32_t v = (ac * (int32_t)s_hann_q15[i]) >> 15;
        s_re[i] = v;
        s_im[i] = 0;
        int32_t a = (v < 0) ? -v : v;
        if (a > max_abs) {
            max_abs = a;
        }
    }

    /* 初始块浮点: 记录需要右移的位数, 不搬数组(惰性移位: 下一级读取时再 >>sh) */
    int8_t scale_exp = 0;
    uint8_t lazy_sh = 0U;
    while (max_abs > FFT_LIMIT) {
        max_abs >>= 1;
        lazy_sh++;
    }
    scale_exp = (int8_t)lazy_sh;

    /* 位反转重排 */
    for (uint16_t i = 0U; i < FFT_N; i++) {
        uint16_t r = (uint16_t)s_bitrev[i];
        if (i < r) {
            int32_t t = s_re[i]; s_re[i] = s_re[r]; s_re[r] = t;
            t         = s_im[i]; s_im[i] = s_im[r]; s_im[r] = t;
        }
    }

    /* 逐级蝶形: 无饱和分支; 级内顺便跟踪最大幅值, 级末只算出下一级需要的右移位数,
     * 实际移位推迟到下一级读取时做(惰性移位), 省掉整段 512 点搬移 */
    for (uint16_t len = 2U; len <= FFT_N; len <<= 1U) {
        uint16_t half = (uint16_t)(len >> 1U);
        uint16_t tw_step = (uint16_t)(FFT_N / len);
        int32_t stage_max = 0;
        int32_t sh = (int32_t)lazy_sh;

        for (uint16_t base = 0U; base < FFT_N; base += len) {
            int32_t *p1r = &s_re[base];
            int32_t *p2r = &s_re[base + half];
            int32_t *p1i = &s_im[base];
            int32_t *p2i = &s_im[base + half];
            uint16_t k = 0U;

            for (uint16_t j = 0U; j < half; j++) {
                int32_t wr = (int32_t)s_cos_q15[k];
                int32_t wi = (int32_t)s_sin_q15[k];
                k = (uint16_t)(k + tw_step);

                int32_t ur = (*p2r) >> sh;
                int32_t ui = (*p2i) >> sh;
                int32_t tr = (wr * ur - wi * ui) >> 15;
                int32_t ti = (wr * ui + wi * ur) >> 15;

                int32_t xr = (*p1r) >> sh;
                int32_t xi = (*p1i) >> sh;
                int32_t ar = xr + tr;
                int32_t ai = xi + ti;
                int32_t br = xr - tr;
                int32_t bi = xi - ti;
                *p1r++ = ar;
                *p1i++ = ai;
                *p2r++ = br;
                *p2i++ = bi;

                /* 无分支绝对值 + 取最大 */
                int32_t m0 = (ar < 0) ? -ar : ar;
                int32_t m1 = (ai < 0) ? -ai : ai;
                int32_t m2 = (br < 0) ? -br : br;
                int32_t m3 = (bi < 0) ? -bi : bi;
                if (m0 < m1) { m0 = m1; }
                if (m2 < m3) { m2 = m3; }
                if (m0 < m2) { m0 = m2; }
                if (m0 > stage_max) { stage_max = m0; }
            }
        }

        lazy_sh = 0U;
        while (stage_max > FFT_LIMIT) {
            stage_max >>= 1;
            lazy_sh++;
        }
        scale_exp = (int8_t)(scale_exp + (int8_t)lazy_sh);
    }

    int32_t fsh = (int32_t)lazy_sh;
    /* 幅度近似 |re| + 0.5*|im|, 按块缩放指数还原; bin0 为直流置 0 */
    mag[0] = 0U;
    for (uint16_t k = 1U; k < FFT_HALF; k++) {
        int32_t ar = s_re[k] >> fsh;
        int32_t ai = s_im[k] >> fsh;
        if (ar < 0) { ar = -ar; }
        if (ai < 0) { ai = -ai; }
        int32_t m = ar + (ai >> 1);
        if (scale_exp > 0) {
            m <<= (uint8_t)scale_exp;
        }
        /* 256 点 FFT 满幅正弦的幅值约为 32*32767, 右移 5 位归一化到 16bit 动态范围 */
        mag[k] = u16_sat((uint32_t)m >> 5);
    }
}

/* 把 .ramfunc 段从 Flash 拷贝到 SRAM (app_init 里调用一次) */
void fft_q15_ram_init(void)
{
    extern uint32_t __ramfunc_load;
    extern uint32_t __ramfunc_start;
    extern uint32_t __ramfunc_end;
    const uint32_t *src = &__ramfunc_load;
    uint32_t *dst = &__ramfunc_start;
    while (dst < &__ramfunc_end) {
        *dst++ = *src++;
    }
}

void fft_q15_to_bands(const uint16_t *mag, uint16_t mag_len,
                      uint16_t *bands, uint16_t band_count)
{
    if ((mag == NULL) || (bands == NULL) || (mag_len < FFT_HALF) ||
        (band_count > CFG_FFT_BANDS)) {
        return;
    }

    for (uint16_t b = 0U; b < band_count; b++) {
        uint16_t lo = s_band_edge[b];
        uint16_t hi = s_band_edge[b + 1U];
        if (hi <= lo) {
            hi = (uint16_t)(lo + 1U);
        }
        if (hi > FFT_HALF) {
            hi = FFT_HALF;
        }
        /* WLED fftAddAvg 风格: 频段内 bin 幅度取平均(比取峰值更平滑稳定)，
         * 再乘该段粉噪补偿(高频提升) */
        uint32_t sum = 0U;
        for (uint16_t k = lo; k < hi; k++) {
            sum += mag[k];
        }
        uint32_t avg = sum / (uint32_t)(hi - lo);
        bands[b] = u16_sat((avg * s_band_pink[b]) / 100U);
    }
}

uint16_t fft_q15_range_avg(const uint16_t *mag, uint16_t mag_len,
                           uint16_t lo, uint16_t hi, uint8_t pink_pct)
{
    if ((mag == NULL) || (mag_len < FFT_HALF)) {
        return 0U;
    }
    if (lo >= FFT_HALF) {
        lo = (uint16_t)(FFT_HALF - 1U);
    }
    if (hi > FFT_HALF) {
        hi = FFT_HALF;
    }
    if (hi <= lo) {
        return 0U;
    }
    uint32_t sum = 0U;
    for (uint16_t k = lo; k < hi; k++) {
        sum += mag[k];
    }
    uint32_t avg = sum / (uint32_t)(hi - lo);
    return u16_sat((avg * (uint32_t)pink_pct) / 100U);
}
