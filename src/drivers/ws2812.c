/* ws2812.c — 螺旋柱状灯带像素缓存、配色、Gamma 校正与 SPI 位流编码
 * 按 ESP32-C3 小智AI led_strip(GRB + WS2812 RMT) 等价时序：
 * SPI1 9MHz, 每 bit 用 12 个 SPI bit:
 *   0 -> 111100000000b (高4/低8), 1 -> 111111110000b (高8/低4)。 */
#include <string.h>
#include "board_config.h"
#include "bsp_ws2812.h"
#include "ws2812.h"

#include "gamma_table.inc"
#include "ws2812_code_tab.inc"

#define PIXEL_BYTES         3U
#define BITS_PER_LED        24U
#define SPI_BYTES_PER_LED   ((BITS_PER_LED * WS2812_SPI_CODE_BITS) / 8U) /* 36 字节/颗 */
#define WS2812_MAX_PHASE_BITS 24U
#define SPI_BUF_LEN         (WS2812_COUNT * SPI_BYTES_PER_LED + \
                             ((WS2812_MAX_PHASE_BITS * WS2812_SPI_CODE_BITS + 7U) / 8U) + \
                             WS2812_SPI_RESET_BYTES)

static uint8_t s_rgb[WS2812_COUNT * PIXEL_BYTES];
static uint8_t s_spi[SPI_BUF_LEN] __attribute__((aligned(4)));
static uint8_t s_phase_zero_bits = 0U;   /* 帧首插入的 0 码个数(0..23) */

void ws2812_init(void)
{
    memset(s_rgb, 0, sizeof(s_rgb));
    memset(s_spi, 0, sizeof(s_spi));
}

void ws2812_set_phase_offset(uint8_t zero_bits)
{
    s_phase_zero_bits = (zero_bits > WS2812_MAX_PHASE_BITS) ? WS2812_MAX_PHASE_BITS : zero_bits;
}

void ws2812_clear(void)
{
    memset(s_rgb, 0, sizeof(s_rgb));
}

void ws2812_set_pixel(uint16_t idx, uint8_t r, uint8_t g, uint8_t b)
{
    if (idx < WS2812_COUNT) {
        s_rgb[idx * PIXEL_BYTES + 0U] = r;
        s_rgb[idx * PIXEL_BYTES + 1U] = g;
        s_rgb[idx * PIXEL_BYTES + 2U] = b;
    }
}

void ws2812_palette_rgb(ws2812_palette_t palette, uint8_t *r, uint8_t *g, uint8_t *b)
{
    switch (palette) {
    case PALETTE_WARM:     *r = 255U; *g = 180U; *b = 107U; break;
    case PALETTE_NEUTRAL:  *r = 255U; *g = 239U; *b = 219U; break;
    case PALETTE_COOL:     *r = 218U; *g = 235U; *b = 255U; break;
    case PALETTE_RAINBOW:
    default:               *r = 255U; *g = 255U; *b = 255U; break;
    }
}

bool ws2812_palette_is_colorful(ws2812_palette_t palette)
{
    return (palette >= PALETTE_RAINBOW) && (palette < PALETTE_COUNT);
}

/* 马卡龙: 柔和奶油色系但饱和度已加深, 6 色闭环 */
static const uint8_t s_macaron[6][3] = {
    {255U, 130U, 165U},   /* 樱花粉 */
    {170U, 125U, 230U},   /* 香芋紫 */
    {100U, 220U, 170U},   /* 薄荷绿 */
    {255U, 215U,  95U},   /* 奶油黄 */
    {105U, 185U, 248U},   /* 天空蓝 */
    {255U, 155U, 105U}    /* 蜜桃橙 */
};

/* 多巴胺: 高饱和明亮撞色, 5 色闭环 */
static const uint8_t s_dopamine[5][3] = {
    {255U, 107U, 107U},   /* 珊瑚红 */
    {255U, 230U,  80U},   /* 柠檬黄 */
    { 92U, 225U, 180U},   /* 薄荷绿 */
    { 80U, 190U, 255U},   /* 天蓝 */
    {185U, 130U, 255U}    /* 薰衣草紫 */
};

/* 沿高度走完一个完整色环(Q8 定点线性插值), 再叠加动态流动相位。
 * base 按 total 等分, 使 pos=0..total-1 均匀铺满 [0,period) 且环回均匀闭合。 */
static void ramp_color(const uint8_t tab[][3], uint16_t steps,
                       uint16_t pos, uint16_t total, uint16_t phase_deg,
                       uint8_t *r, uint8_t *g, uint8_t *b)
{
    uint32_t period = (uint32_t)steps * 256U;
    uint32_t base = ((uint32_t)pos * period) / ((total > 0U) ? total : 1U);
    uint32_t shift = ((uint32_t)(phase_deg % 360U) * period) / 360U;
    uint32_t v = (base + shift) % period;
    uint16_t i = (uint16_t)(v >> 8);
    uint16_t f = (uint16_t)(v & 0xFFU);
    uint16_t j = (uint16_t)((i + 1U) % steps);

    *r = (uint8_t)(((uint32_t)tab[i][0] * (256U - f) + (uint32_t)tab[j][0] * f) >> 8);
    *g = (uint8_t)(((uint32_t)tab[i][1] * (256U - f) + (uint32_t)tab[j][1] * f) >> 8);
    *b = (uint8_t)(((uint32_t)tab[i][2] * (256U - f) + (uint32_t)tab[j][2] * f) >> 8);
}

void ws2812_palette_color(ws2812_palette_t palette, uint16_t pos, uint16_t total,
                          uint16_t phase_deg, uint8_t *r, uint8_t *g, uint8_t *b)
{
    if ((r == NULL) || (g == NULL) || (b == NULL)) {
        return;
    }

    switch (palette) {
    case PALETTE_RAINBOW: {
        uint16_t hue = (uint16_t)(((uint32_t)pos * 360U /
                                   ((total > 0U) ? total : 1U)) + phase_deg) % 360U;
        ws2812_hsv_rgb(hue, r, g, b);
        break;
    }
    case PALETTE_MACARON:
        ramp_color(s_macaron, 6U, pos, total, phase_deg, r, g, b);
        break;
    case PALETTE_DOPAMINE:
        ramp_color(s_dopamine, 5U, pos, total, phase_deg, r, g, b);
        break;
    default:
        ws2812_palette_rgb(palette, r, g, b);
        break;
    }
}

void ws2812_hsv_rgb(uint16_t hue, uint8_t *r, uint8_t *g, uint8_t *b)
{
    uint16_t h = (uint16_t)(hue % 360U);
    uint8_t sector = (uint8_t)(h / 60U);
    uint16_t frac = (uint16_t)((h % 60U) * 255U / 60U);
    uint16_t up = 255U;
    uint16_t down = (uint16_t)(255U - frac);
    uint16_t lo = 0U;

    switch (sector) {
    case 0: *r = (uint8_t)up;   *g = (uint8_t)frac; *b = (uint8_t)lo;    break;
    case 1: *r = (uint8_t)down; *g = (uint8_t)up;   *b = (uint8_t)lo;    break;
    case 2: *r = (uint8_t)lo;   *g = (uint8_t)up;   *b = (uint8_t)frac;  break;
    case 3: *r = (uint8_t)lo;   *g = (uint8_t)down; *b = (uint8_t)up;    break;
    case 4: *r = (uint8_t)frac; *g = (uint8_t)lo;   *b = (uint8_t)up;    break;
    default:*r = (uint8_t)up;   *g = (uint8_t)lo;   *b = (uint8_t)down;  break;
    }
}

bool ws2812_is_busy(void)
{
    return bsp_ws2812_is_busy();
}

uint8_t ws2812_gamma_encode(uint8_t level)
{
    if (level == 0U) {
        return 0U;
    }
    uint8_t lo = 0U;
    uint8_t hi = 255U;
    /* 找最小 raw 使 s_gamma8[raw] >= level */
    while (lo < hi) {
        uint8_t mid = (uint8_t)((lo + hi) >> 1);
        if (s_gamma8[mid] < level) {
            lo = (uint8_t)(mid + 1U);
        } else {
            hi = mid;
        }
    }
    return lo;
}

bool ws2812_refresh(uint8_t brightness_pct)
{
    if (bsp_ws2812_is_busy()) {
        return false;
    }
    uint32_t br = (brightness_pct > 100U) ? 100U : brightness_pct;
    uint16_t scale = (uint16_t)((br * 256UL) / 100UL);   /* Q8 亮度系数: 100% -> 256 */

    if (s_phase_zero_bits == 0U) {
        /* 快路径: 查表编码 (每字节 -> 12 字节位流), 表与缓冲均 4 字节对齐,
         * 每次直接 3 个 uint32 拷贝 (替代逐字节 memcpy 库调用, 编码耗时约 1ms -> 0.1ms) */
        uint8_t *out = s_spi;
        for (uint16_t i = 0U; i < WS2812_COUNT; i++) {
            const uint8_t *px = &s_rgb[i * PIXEL_BYTES];
            uint8_t g = (uint8_t)((s_gamma8[px[1]] * scale) >> 8);
            uint8_t r = (uint8_t)((s_gamma8[px[0]] * scale) >> 8);
            uint8_t b = (uint8_t)((s_gamma8[px[2]] * scale) >> 8);
            /* WS2812 物理线序 GRB (与 ESP-IDF LED_STRIP_COLOR_COMPONENT_FMT_GRB 一致) */
            const uint32_t *tg = (const uint32_t *)(const void *)s_code_tab[g];
            const uint32_t *tr = (const uint32_t *)(const void *)s_code_tab[r];
            const uint32_t *tb = (const uint32_t *)(const void *)s_code_tab[b];
            uint32_t *o32 = (uint32_t *)(void *)out;
            o32[0] = tg[0]; o32[1] = tg[1]; o32[2] = tg[2];
            o32[3] = tr[0]; o32[4] = tr[1]; o32[5] = tr[2];
            o32[6] = tb[0]; o32[7] = tb[1]; o32[8] = tb[2];
            out += 36U;
        }
        /* 仅清帧尾复位低电平区, 不再整帧 memset 3KB */
        memset(&s_spi[WS2812_COUNT * SPI_BYTES_PER_LED], 0,
               (size_t)(SPI_BUF_LEN - WS2812_COUNT * SPI_BYTES_PER_LED));
        /* 帧首第 1 个码元少发 1 个高比特 (补偿 SPI 启动首码元被拉长):
         * 4高(0xF0) -> 3高(0xE0), 8高(0xFF) -> 7高(0xFE) */
        if (s_spi[0] == 0xFFU) {
            s_spi[0] = 0xFEU;
        } else if (s_spi[0] == 0xF0U) {
            s_spi[0] = 0xE0U;
        }
        uint16_t total_bytes = (uint16_t)(WS2812_COUNT * SPI_BYTES_PER_LED +
                                          WS2812_SPI_RESET_BYTES);
        return bsp_ws2812_start(s_spi, total_bytes);
    }

    memset(s_spi, 0, sizeof(s_spi));                      /* 慢路径: 位或拼接前先清零 */
    uint16_t pos = 0U;                                    /* 慢路径(带帧首相位补偿): SPI bit 游标 */
    /* 帧首相位补偿: 插入 s_phase_zero_bits 个完整 0 码 */
    for (uint8_t p = 0U; p < s_phase_zero_bits; p++) {
        for (uint8_t s = 0U; s < 5U; s++) {
            s_spi[pos >> 3U] |= (uint8_t)(1U << (7U - (pos & 7U)));
            pos++;
        }
        pos += (uint16_t)(WS2812_SPI_CODE_BITS - 5U);
    }
    for (uint16_t i = 0U; i < WS2812_COUNT; i++) {
        uint8_t r = (uint8_t)((s_gamma8[s_rgb[i * PIXEL_BYTES + 0U]] * scale) >> 8);
        uint8_t g = (uint8_t)((s_gamma8[s_rgb[i * PIXEL_BYTES + 1U]] * scale) >> 8);
        uint8_t b = (uint8_t)((s_gamma8[s_rgb[i * PIXEL_BYTES + 2U]] * scale) >> 8);
        /* WS2812 物理线序 GRB (与 ESP-IDF LED_STRIP_COLOR_COMPONENT_FMT_GRB 一致) */
        uint8_t bytes[3] = {g, r, b};
        for (uint8_t ch = 0U; ch < 3U; ch++) {
            for (uint8_t bit = 0U; bit < 8U; bit++) {
                bool one = ((bytes[ch] >> (7U - bit)) & 1U) != 0U;
                uint8_t high_bits = one ? 8U : 4U;        /* 1码8高4低 / 0码4高8低 */
                /* 帧首第 1 个码元: SPI 外设启动 DMA 传输时首比特的高电平会比
                 * 正常码元长 0~1.5 个 SPI bit(约 0.11~0.17us)。低亮度时首比特是
                 * 0 码(4 高), 被拉长到 ~0.55us 左右, 正好卡在 WS2812 0/1 判别边界,
                 * 首颗灯珠偶发把 MSB 误判为 1 而突亮闪烁 -> 首码元少发 1 个高比特
                 * 作为补偿: 0码 3 高(0.333us) / 1码 7 高(0.778us), 两种情形均在
                 * WS2812 规范内, 不受启动拉长量影响。 */
                if ((s_phase_zero_bits == 0U) && (i == 0U) && (ch == 0U) && (bit == 0U)) {
                    high_bits--;
                }
                for (uint8_t s = 0U; s < high_bits; s++) {
                    s_spi[pos >> 3U] |= (uint8_t)(1U << (7U - (pos & 7U)));
                    pos++;
                }
                pos += (uint16_t)(WS2812_SPI_CODE_BITS - high_bits);
            }
        }
    }
    /* 帧尾复位低电平 (s_spi 尾部已清零) */
    uint16_t total_bytes = (uint16_t)(((pos + 7U) / 8U) + WS2812_SPI_RESET_BYTES);
    return bsp_ws2812_start(s_spi, total_bytes);
}
