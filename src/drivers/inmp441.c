/* inmp441.c — 从 bsp_i2s 环形缓冲取样本, 2:1 抽取后滑窗输出 256 点 FFT 帧
 * 原始 17578.125Hz(SPI2 模拟 I2S 采集); 每 2 个原始样本取平均 -> 8789.06Hz,
 * FFT 分辨率 34.33Hz/bin。v4.17.2 起改为重叠滑窗: 窗长 256 点不变,
 * 每推进 CFG_FFT_HOP=44 个新样本就输出一帧, FFT 更新率 = 8789/44 ≈ 199.75Hz,
 * 与 WS2812 200Hz 刷新同频(原来每 256 样本一帧仅 34.3Hz)。 */
#include <stddef.h>
#include <string.h>
#include "board_config.h"
#include "bsp_i2s.h"
#include "inmp441.h"

static int16_t  s_win[CFG_FFT_N];   /* 滑窗: 最近 N 个抽取后样本(环形) */
static int16_t  s_ready[CFG_FFT_N]; /* 已就绪待取走的帧 */
static uint16_t s_wpos = 0U;        /* 下一写入位置(也指向窗内最旧样本) */
static uint16_t s_total = 0U;       /* 已入窗样本数(饱和到 N) */
static uint16_t s_hop = 0U;         /* 距上次出帧已推进的新样本数 */
static bool     s_ready_flag = false;
static int32_t  s_acc = 0;
static uint8_t  s_cnt = 0U;
static uint32_t s_frame_cnt = 0U;

#ifdef CFG_AUDIO_TEST_SIGNAL
/* 无麦克风联调(默认关闭): 合成 3 音测试信号(约 220Hz/900Hz/2700Hz @8789Hz,
 * 三角波, 轮换门控), 仅用于验证 FFT->频段->灯柱渲染链路 */
static bool inmp441_test_poll(int16_t *frame_out)
{
    static uint16_t ph[3] = {0U, 0U, 0U};
    static const uint16_t inc[3] = {1678U, 6711U, 20133U};
    static uint32_t n = 0U;
    for (uint16_t i = 0U; i < CFG_FFT_N; i++) {
        int32_t v = 0;
        for (uint8_t k = 0U; k < 3U; k++) {
            ph[k] = (uint16_t)(ph[k] + inc[k]);
            uint16_t p = ph[k];
            int32_t tri = (p < 32768U) ? ((int32_t)p - 16384) : (49152 - (int32_t)p);
            if ((((n >> 13) + k) % 3U) != 0U) {
                v += tri;
            }
        }
        frame_out[i] = (int16_t)(v >> 1);
        n++;
    }
    s_frame_cnt++;
    return true;
}
#endif

void inmp441_init(void)
{
    memset(s_win, 0, sizeof(s_win));
    memset(s_ready, 0, sizeof(s_ready));
    s_wpos = 0U;
    s_total = 0U;
    s_hop = 0U;
    s_ready_flag = false;
    s_acc = 0;
    s_cnt = 0U;
    s_frame_cnt = 0U;
}

/* 按时间顺序把滑窗内容复制到就绪帧: 窗内最旧样本位于 s_wpos */
static void win_emit(void)
{
    uint16_t first = (uint16_t)(CFG_FFT_N - s_wpos);
    memcpy(s_ready, &s_win[s_wpos], (size_t)first * sizeof(int16_t));
    if (s_wpos > 0U) {
        memcpy(&s_ready[first], s_win, (size_t)s_wpos * sizeof(int16_t));
    }
    s_ready_flag = true;
}

bool inmp441_poll(int16_t *frame_out, uint16_t frame_len)
{
    if ((frame_out == NULL) || (frame_len != CFG_FFT_N)) {
        return false;
    }
#ifdef CFG_AUDIO_TEST_SIGNAL
    return inmp441_test_poll(frame_out);
#endif
    int16_t raw[64];
    uint16_t cnt = 0U;
    if (!bsp_i2s_take_half(raw, &cnt)) {
        return false;
    }

    for (uint16_t i = 0U; i < cnt; i++) {
        s_acc += raw[i];
        if (++s_cnt < 2U) {
            continue;
        }
        int16_t y = (int16_t)(s_acc >> 1);
        s_acc = 0;
        s_cnt = 0U;

        s_win[s_wpos] = y;
        s_wpos = (uint16_t)((s_wpos + 1U) & (CFG_FFT_N - 1U));
        if (s_total < CFG_FFT_N) {
            s_total++;
            if (s_total == CFG_FFT_N) {
                win_emit();
                s_hop = 0U;
            }
        } else if (++s_hop >= CFG_FFT_HOP) {
            s_hop = 0U;
            win_emit();
        }
    }

    if (s_ready_flag) {
        s_ready_flag = false;
        memcpy(frame_out, s_ready, sizeof(s_ready));
        s_frame_cnt++;
        return true;
    }
    return false;
}

uint32_t inmp441_frame_count(void)
{
    return s_frame_cnt;
}

uint32_t inmp441_overrun_count(void)
{
    return bsp_i2s_overrun_count();
}

bool inmp441_is_alive(void)
{
#ifdef CFG_AUDIO_TEST_SIGNAL
    return true;
#else
    return bsp_i2s_is_alive();
#endif
}
