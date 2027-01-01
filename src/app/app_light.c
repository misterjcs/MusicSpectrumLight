/* app_light.c — 常亮与流动模式 */
#include "board_config.h"
#include "ws2812.h"
#include "app_light.h"

/* 流动模式参数:
 *   彩色方案(彩虹/马卡龙/多巴胺): 整条亮度恒定, 色相沿螺旋闭环流动, 首尾环形无缝
 *   白色方案(暖白/中性白/冷白): 一条暗谷扫过, 亮区约占 2/3, 暗谷不熄灭
 *   FLOW_HUE_MS      : 彩色方案色相沿高度移动 360° 所需时间
 *   FLOW_VALLEY_MS   : 白色方案暗谷沿螺旋走完整条灯带的时间
 *   FLOW_DARK_SPAN   : 白色方案暗谷沿螺旋方向的总颗数(约 3/7 条)
 *   FLOW_VALLEY_FLOOR: 暗谷最暗处亮度(0..255)
 *   位置用 Q8 定点 + 环形距离, 第 84 颗与第 1 颗首尾相连, 流动无跳变 */
#define FLOW_HUE_MS        5760UL
#define FLOW_VALLEY_MS     2400UL
#define FLOW_DARK_SPAN     (WS2812_COUNT * 3U / 7U)
#define FLOW_VALLEY_FLOOR  120U

void app_light_solid(ws2812_palette_t palette)
{
    uint8_t r, g, b;
    bool colorful = ws2812_palette_is_colorful(palette);
    if (colorful) {
        /* 细高柱: 三种动态配色均沿高度渐变, 而非每圈重复 */
        for (uint16_t i = 0U; i < WS2812_COUNT; i++) {
            ws2812_palette_color(palette, (uint16_t)(i / WS2812_PER_TURN),
                                 WS2812_RINGS, 0U, &r, &g, &b);
            ws2812_set_pixel(i, r, g, b);
        }
    } else {
        ws2812_palette_rgb(palette, &r, &g, &b);
        for (uint16_t i = 0U; i < WS2812_COUNT; i++) {
            ws2812_set_pixel(i, r, g, b);
        }
    }
}

void app_light_flow(ws2812_palette_t palette, uint32_t now_ms)
{
    bool colorful = ws2812_palette_is_colorful(palette);
    uint16_t phase = (uint16_t)(((now_ms % FLOW_HUE_MS) * 360UL) / FLOW_HUE_MS);
    /* 暗谷中心位置(Q8 定点), 沿灯链环形反向推进(与彩色方案色相流动方向一致),
     * 跨第 84 颗->第 1 颗连续 */
    uint32_t span_q8 = (uint32_t)WS2812_COUNT * 256UL;
    uint32_t t_ms = now_ms % FLOW_VALLEY_MS;
    uint32_t center_q8 = ((FLOW_VALLEY_MS - t_ms) * span_q8) / FLOW_VALLEY_MS;
    uint32_t half_q8 = ((uint32_t)FLOW_DARK_SPAN * 256UL) / 2UL;

    for (uint16_t i = 0U; i < WS2812_COUNT; i++) {
        uint8_t r, g, b;
        if (colorful) {
            /* 彩色: 亮度恒定, 色相沿螺旋闭环流动 */
            ws2812_palette_color(palette, (uint16_t)(i / WS2812_PER_TURN),
                                 WS2812_RINGS, phase, &r, &g, &b);
            ws2812_set_pixel(i, r, g, b);
            continue;
        }

        ws2812_palette_rgb(palette, &r, &g, &b);
        /* 白色: 环形最近距离, 只有暗谷带变暗, 带外全部满亮 */
        int32_t diff = (int32_t)((uint32_t)i * 256UL) - (int32_t)center_q8;
        uint32_t ad = (diff >= 0) ? (uint32_t)diff : (uint32_t)(-diff);
        if (ad > (span_q8 / 2UL)) {
            ad = span_q8 - ad;
        }
        uint8_t level = 255U;
        if (ad < half_q8) {
            level = (uint8_t)(FLOW_VALLEY_FLOOR +
                              (ad * (255U - FLOW_VALLEY_FLOOR)) / half_q8);
        }
        ws2812_set_pixel(i,
                         (uint8_t)(((uint32_t)r * level) / 255U),
                         (uint8_t)(((uint32_t)g * level) / 255U),
                         (uint8_t)(((uint32_t)b * level) / 255U));
    }
}
