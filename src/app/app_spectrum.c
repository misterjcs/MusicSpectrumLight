/* app_spectrum.c — 频谱1(瀑布图) / 频谱2(单柱+重力峰值) / 频谱3(重力球)
 * 频谱1: 6 频段 × 14 行时间滚动瀑布图 (v4.12.0)
 *
 * 物理拓扑: 细高圆柱外壁螺旋缠绕 14 圈、每圈 6 颗 (84 颗)。
 *   idx = ring * 6 + pos,  ring=0(底)..13(顶),  pos=0..5(绕柱一周)。
 * 瀑布图映射:
 *   同一 pos 跨 14 圈在同一竖直母线上 -> 6 列 = 6 个对数频段(低->高),
 *   14 圈 = 时间历史(ring0 最新、向上依次变旧); 每 WATERFALL_STEP_MS
 *   整体上移一行并把当前 6 个频段电平写入 ring0。
 *   颜色: 彩色配色按列(pos)沿色环取色, 白光配色用色温; 亮度 = 该格电平。
 *
 * 每频段信号链(与 v4.11 单柱相同, 逐频段独立):
 *   FFT 频段平均 + 粉噪补偿 -> 3 帧中值滤波去尖峰 -> 减底噪基线
 *   -> 逐段增益均衡(高频段能量天然小) -> 固定刻度平方根映射
 *   -> 快起慢落平滑 -> 0..255 电平。
 *   亮度经 ws2812_gamma_encode() 反查 gamma 表, 视觉线性。
 * v4.13.0: 移除会抹平动态的前向压缩器, 改用分段增益 + sqrt(4*sig) 固定刻度,
 *          使 0..16000 的信号跨越 0..255 的完整亮度区间。 */
#include <string.h>
#include "board_config.h"
#include "ws2812.h"
#include "app_spectrum.h"
#include "spectrum_tone_table.inc"

#define BANDS            CFG_FFT_BANDS        /* 6 个频段 = 6 列 */
#define ROWS             WS2812_RINGS         /* 14 行 = 时间历史 */

/* 实测安静环境各频段 raw(频段内 bin 平均 x 粉噪权重):
 *   底->高约 1k~5k / 0.6k~1.7k / 0.2k~2k / 0.1k~0.8k / 50~300 / 15~40,
 *   低频受环境隆隆声影响大, 高频底噪很小, 因此按频段分别设门限。 */
static const uint16_t s_noise_floor[BANDS] = {
    2800U, 1500U, 1500U, 850U, 350U, 100U
};
#define LOG_FLOOR_SIG    64U        /* 死区: 低于此值的残余底噪直接归零 */
#define CONTRAST_LO      80U        /* 对比度拉伸下限 */
#define CONTRAST_HI      220U       /* 对比度拉伸上限 */
#define LOG_LO_Q8        2469U      /* log2(800)*256: 输出 0 的下限 */
#define LOG_HI_Q8        3658U      /* log2(20000)*256: 输出 255 的上限 */

/* log2 尾数查表: tab[i] = round(256*log2((256+i)/256)), i=0..255 */
static const uint8_t s_log2_tab[256] = {
      0,   1,   3,   4,   6,   7,   9,  10,  11,  13,  14,  16,  17,  18,  20,  21,
     22,  24,  25,  26,  28,  29,  30,  32,  33,  34,  36,  37,  38,  40,  41,  42,
     44,  45,  46,  47,  49,  50,  51,  52,  54,  55,  56,  57,  59,  60,  61,  62,
     63,  65,  66,  67,  68,  69,  71,  72,  73,  74,  75,  77,  78,  79,  80,  81,
     82,  84,  85,  86,  87,  88,  89,  90,  92,  93,  94,  95,  96,  97,  98,  99,
    100, 102, 103, 104, 105, 106, 107, 108, 109, 110, 111, 112, 113, 114, 116, 117,
    118, 119, 120, 121, 122, 123, 124, 125, 126, 127, 128, 129, 130, 131, 132, 133,
    134, 135, 136, 137, 138, 139, 140, 141, 142, 143, 144, 145, 146, 147, 148, 149,
    150, 151, 152, 153, 154, 155, 155, 156, 157, 158, 159, 160, 161, 162, 163, 164,
    165, 166, 167, 168, 169, 169, 170, 171, 172, 173, 174, 175, 176, 177, 178, 178,
    179, 180, 181, 182, 183, 184, 185, 185, 186, 187, 188, 189, 190, 191, 192, 192,
    193, 194, 195, 196, 197, 198, 198, 199, 200, 201, 202, 203, 203, 204, 205, 206,
    207, 208, 208, 209, 210, 211, 212, 212, 213, 214, 215, 216, 216, 217, 218, 219,
    220, 220, 221, 222, 223, 224, 224, 225, 226, 227, 228, 228, 229, 230, 231, 231,
    232, 233, 234, 234, 235, 236, 237, 238, 238, 239, 240, 241, 241, 242, 243, 244,
    244, 245, 246, 247, 247, 248, 249, 249, 250, 251, 252, 252, 253, 254, 255, 255,
};

/* 逐段幅度均衡(Q8, 100=1.0x): 高频段能量天然小, 按实测比例抬高 */
static const uint16_t s_band_gain[BANDS] = {
    100U, 100U, 120U, 150U, 200U, 300U
};

#define WATERFALL_STEP_MS 55U       /* 每行滚动间隔: 14 行 ≈ 0.77s 历史 */

static uint8_t  s_level[BANDS];          /* 各频段 0..255 平滑电平 */
static uint16_t s_prev1[BANDS];          /* 中值滤波前 1 帧 */
static uint16_t s_prev2[BANDS];          /* 中值滤波前 2 帧 */
static uint8_t  s_hist[ROWS][BANDS];     /* 瀑布历史: [行][列], 行0=最新 */
static uint32_t s_last_step_ms;          /* 上次滚动时刻 */
static uint32_t s_level_last_ms;         /* band_levels_update 上次调用时刻(按 dt 积分) */

/* 对数电平映射: sig -> 0..255
 *   用 Q8 定点求 log2(sig), 再线性映射 [log2(800), log2(20000)] -> [0, 255]。
 *   对数刻度让小声也能亮起、大声不顶满, 保留整段动态。 */
static uint8_t log_level(uint32_t sig)
{
    if (sig < LOG_FLOOR_SIG) {
        return 0U;
    }
    int16_t e = 0;
    uint32_t x = sig;
    while (x >= 512U) {
        x >>= 1;
        e++;
    }
    while (x < 256U) {
        x <<= 1;
        e--;
    }
    int32_t q8 = ((int32_t)e + 8) * 256 + (int32_t)s_log2_tab[x - 256U];
    if (q8 <= (int32_t)LOG_LO_Q8) {
        return 0U;
    }
    uint32_t out = ((uint32_t)(q8 - (int32_t)LOG_LO_Q8) * 255UL) /
                   (uint32_t)(LOG_HI_Q8 - LOG_LO_Q8);
    if (out > 255UL) {
        out = 255UL;
    }
    /* 对比度拉伸: 把 80..220 的常用区间铺满 0..255, 让强弱差异更醒目 */
    if (out <= CONTRAST_LO) {
        return 0U;
    }
    out = ((out - CONTRAST_LO) * 255UL) / (uint32_t)(CONTRAST_HI - CONTRAST_LO);
    return (out > 255UL) ? 255U : (uint8_t)out;
}

/* 3 帧中值滤波: 剔除单帧底噪尖峰, 持续声音保持原幅度 */
static uint16_t median3(uint16_t a, uint16_t b, uint16_t c)
{
    if (a > b) { uint16_t t = a; a = b; b = t; }
    if (b > c) { uint16_t t = b; b = c; c = t; }
    if (a > b) { b = a; }
    return b;
}

void app_spectrum_init(void)
{
    for (uint8_t b = 0U; b < BANDS; b++) {
        s_level[b] = 0U;
        s_prev1[b] = 0U;
        s_prev2[b] = 0U;
    }
    memset(s_hist, 0, sizeof(s_hist));
    s_last_step_ms = 0U;
    s_level_last_ms = 0U;
}

/* 亮度档位下标(0..4 对应 20/40/60/80/100%): 每档用不同色调曲线补偿,
 * 使低亮度下不被全局缩放压扁、高亮度下不发白, 各档都保持明显明暗对比 */
static uint8_t tone_index(uint8_t brightness_pct)
{
    if (brightness_pct <= CFG_BRIGHT_MIN) {
        return 0U;
    }
    uint8_t di = (uint8_t)((brightness_pct - CFG_BRIGHT_MIN) / CFG_BRIGHT_STEP);
    return (di > 4U) ? 4U : di;
}

/* 频段电平包络时间常数(ms): 快起慢落(参考 IEC PPM: attack 10~50ms, release
 * 150~300ms)。旧实现按"每帧"混合(3/4 起、1/6 落), 在 34Hz 帧率下约等于
 * 30ms/170ms; 但 FFT 提速到 200Hz 后同样的每帧系数变成 7ms/30ms, 频段电平
 * 逐帧抖动 -> 画面闪烁。改为按 dt 积分后与帧率无关, 各模式都恢复稳重观感。 */
#define BAND_ATTACK_TAU_MS   35U
#define BAND_RELEASE_TAU_MS  180U

/* 6 频段逐段信号链(频谱1/3/4 共用): 中值滤波 -> 减底噪 -> 增益均衡
 * -> 对数+对比度映射 -> 按 dt 的非对称包络(快起慢落), 输出 0..255 到 s_level[] */
static void band_levels_update(const uint16_t *bands, uint16_t band_count,
                               uint32_t now_ms)
{
    int32_t dt = (int32_t)(now_ms - s_level_last_ms);
    s_level_last_ms = now_ms;
    if (dt <= 0) {
        dt = 1;
    } else if (dt > 100) {
        dt = 100;
    }

    for (uint8_t b = 0U; b < BANDS; b++) {
        uint32_t raw = ((bands != NULL) && (b < band_count)) ? bands[b] : 0U;
        if (raw > 65535U) {
            raw = 65535U;
        }
        uint16_t med = median3(s_prev2[b], s_prev1[b], (uint16_t)raw);
        s_prev2[b] = s_prev1[b];
        s_prev1[b] = (uint16_t)raw;

        uint32_t floor = (uint32_t)s_noise_floor[b];
        uint32_t sig = ((uint32_t)med > floor) ? ((uint32_t)med - floor) : 0U;
        uint32_t sig_scaled = (sig * (uint32_t)s_band_gain[b]) / 100U;

        uint16_t target = (uint16_t)log_level(sig_scaled);

        int32_t diff = (int32_t)target - (int32_t)s_level[b];
        int32_t tau = (diff >= 0) ? (int32_t)BAND_ATTACK_TAU_MS
                                  : (int32_t)BAND_RELEASE_TAU_MS;
        int32_t step = (diff * dt) / (tau + dt);
        if ((step == 0) && (diff != 0)) {
            step = (diff > 0) ? 1 : -1;
        }
        int32_t v = (int32_t)s_level[b] + step;
        if (v < 0) { v = 0; }
        if (v > 255) { v = 255; }
        s_level[b] = (uint8_t)v;
    }
}

void app_spectrum_update(const uint16_t *bands, uint16_t band_count,
                         ws2812_palette_t palette, uint32_t now_ms,
                         uint8_t brightness_pct)
{
    uint8_t di = tone_index(brightness_pct);

    /* 1) 逐频段处理 */
    band_levels_update(bands, band_count, now_ms);

    /* 2) 到时间步: 历史整体上移一行, 新电平写入 ring0
     *    用累加保持固定节拍(不随调用抖动), 落后超过 2 步时直接对齐, 避免连补多行 */
    if ((now_ms - s_last_step_ms) >= WATERFALL_STEP_MS) {
        s_last_step_ms += WATERFALL_STEP_MS;
        if ((now_ms - s_last_step_ms) >= (WATERFALL_STEP_MS * 2U)) {
            s_last_step_ms = now_ms;
        }
        for (uint8_t r = (uint8_t)(ROWS - 1U); r > 0U; r--) {
            for (uint8_t b = 0U; b < BANDS; b++) {
                s_hist[r][b] = s_hist[r - 1U][b];
            }
        }
        for (uint8_t b = 0U; b < BANDS; b++) {
            s_hist[0][b] = s_level[b];
        }
    }

    /* 3) 渲染 6x14 瀑布: 列=频段(颜色), 行=时间(从底到顶变旧) */
    ws2812_clear();
    bool colorful = ws2812_palette_is_colorful(palette);
    uint8_t base_r = 0U, base_g = 0U, base_b = 0U;
    if (!colorful) {
        ws2812_palette_rgb(palette, &base_r, &base_g, &base_b);
    }

    for (uint8_t b = 0U; b < BANDS; b++) {
        uint8_t cr = base_r, cg = base_g, cb = base_b;
        if (colorful) {
            ws2812_palette_color(palette, b, BANDS, 0U, &cr, &cg, &cb);
        }
        for (uint8_t r = 0U; r < ROWS; r++) {
            uint8_t lvl = s_hist[r][b];
            if (lvl == 0U) {
                continue;
            }
            /* 越旧的行略微衰减(顶部约 0.69x), 让滚动方向/流动感更明显 */
            if (r > 0U) {
                lvl = (uint8_t)(((uint16_t)lvl * (255U - 6U * r)) / 255U);
                if (lvl == 0U) {
                    continue;
                }
            }
            lvl = s_tone_tab[di][lvl];   /* 该亮度档的明暗对比曲线 */
            if (lvl == 0U) {
                continue;
            }
            uint8_t k = ws2812_gamma_encode(lvl);
            uint8_t out_r = (uint8_t)(((uint16_t)cr * k) / 255U);
            uint8_t out_g = (uint8_t)(((uint16_t)cg * k) / 255U);
            uint8_t out_b = (uint8_t)(((uint16_t)cb * k) / 255U);
            uint16_t idx = (uint16_t)((uint16_t)r * WS2812_PER_TURN + b);
            ws2812_set_pixel(idx, out_r, out_g, out_b);
        }
    }
}

/* ===================== 频谱2: 单频段 14 级人声柱 + 重力峰值点 =====================
 * 6 个频段合成为一个人声频段(bin 4..100 ≈ 137Hz~3.43kHz, 粉噪补偿 115),
 * 沿竖直方向点亮 0..14 圈: 底部暗、顶部亮(168→255 渐变), 顶圈按亚级高度
 * 部分点亮(Q8 柱高, 滑动更细腻)。顶部另有一个"峰值点"环: 音量升高时被柱顶
 * 推着上走, 音量回落后在重力作用下加速下落(自由落体), 落到柱顶即停,
 * 形成带节奏感的余韵; 峰值环用同一列色满亮显示, 不再出现白色环。
 */
#define BAR_BIN_LO        4U         /* 人声频段起始 bin ≈ 137Hz */
#define BAR_BIN_HI        100U       /* 人声频段结束 bin ≈ 3.43kHz */
#define BAR_PINK_PCT      115U       /* 粉噪补偿(百分比) */
#define BAR_NOISE_FLOOR   1100U      /* 单频段安静底噪基线(实测安静约 500~660) */
#define BAR_DEADZONE      24U        /* 残差死区 */
/* 单柱用 log2 定点映射(而非 sqrt 固定刻度): 响度变化是 dB 关系, sqrt 在
 * sig≈4000(约 raw 5100) 就顶满 255, 持续大声时整柱常亮在顶部看不出变化;
 * 对数映射把 sig 120~20000 铺满 0~255(每加倍 buck 约 +34 级), 音量再大
 * 也还有余量, 强弱起伏始终可见。 */
#define BAR_LOG_FLOOR     64U        /* 死区: 低于此值直接归零 */
#define BAR_LOG_LO_Q8     1618U      /* log2(80)*256: 输出 0 的下限 */
#define BAR_LOG_HI_Q8     3658U      /* log2(20000)*256: 输出 255 的上限 */
/* 对比度拉伸: 对数输出把常用音乐区间压在中段(实测仅 100~180),
 * 柱高只剩 1~2 圈的变化; 把 45~210 铺满 0~255(折中区间, 兼顾跳动与余量),
 * 小声(对数输出 <45)保持全黑, 对数输出 >210(约 raw 9000+)才顶满 */
#define BAR_CONTRAST_LO   45U        /* 拉伸下限 */
#define BAR_CONTRAST_HI   210U       /* 拉伸上限 */
#define BAR_GRAD_BOTTOM   168U       /* 柱体底部亮度(满幅时 0.66x) */
#define BAR_GRAD_TOP      255U       /* 柱体顶部亮度 */
/* 重力: 峰值环从顶落到底(14 圈)约 1.9s -> 0.5*g*t^2=14 -> g≈8 圈/s^2
 * Q8 单位: g_q8 = 8*256 = 2048 */
#define BAR_GRAVITY_Q8    2048L
/* ---- 参考成熟方案(VU/PPM 表、ESP32-SpectrumAnalyzer、audioMotion)的信号处理 ---- */
#define BAR_ATTACK_TAU_MS   10U      /* 快起时间常数(ms): PPM attack 5~10ms, 一跳就亮 */
#define BAR_RELEASE_TAU_MS  130U     /* 慢落时间常数(ms): 回落平滑有惯性, 按 dt 计算与帧率无关 */
#define BAR_PEAK_HOLD_MS    250U     /* 峰值保持: 顶到柱顶后停 250ms 再开始下落 */
#define BAR_GATE_HYST       180U     /* 噪声门迟滞: 开门 floor+180 / 关门 floor-180 */
#define BAR_GATE_HOLD_MS    200U     /* 噪声门关闭延时: 短暂低于下限仍保持开门 */

static uint8_t  s_bar_level;         /* 0..255 平滑电平 */
static uint16_t s_bar_prev1;
static uint16_t s_bar_prev2;
static int32_t  s_bar_peak_q8;       /* 峰值高度 Q8 圈单位 (0..ROWS*255) */
static int32_t  s_bar_vel_q8;        /* 峰值下落速度 Q8 圈/秒 */
static uint32_t s_bar_last_ms;
static uint32_t s_bar_peak_hold_ms;  /* 峰值保持计时 */
static uint32_t s_bar_gate_hold_ms;  /* 噪声门关闭延时计时 */
static bool     s_bar_gate_open;     /* 噪声门状态 */

void app_spectrum_bar_init(void)
{
    s_bar_level = 0U;
    s_bar_prev1 = 0U;
    s_bar_prev2 = 0U;
    s_bar_peak_q8 = 0;
    s_bar_vel_q8 = 0;
    s_bar_last_ms = 0U;
    s_bar_peak_hold_ms = 0U;
    s_bar_gate_hold_ms = 0U;
    s_bar_gate_open = false;
}

/* 单柱电平映射: 对数刻度 sig -> 0..255, 大声有余量不顶满 */
static uint8_t bar_log_level(uint32_t sig)
{
    if (sig < BAR_LOG_FLOOR) {
        return 0U;
    }
    int16_t e = 0;
    uint32_t x = sig;
    while (x >= 512U) {
        x >>= 1;
        e++;
    }
    while (x < 256U) {
        x <<= 1;
        e--;
    }
    int32_t q8 = ((int32_t)e + 8) * 256 + (int32_t)s_log2_tab[x - 256U];
    if (q8 <= (int32_t)BAR_LOG_LO_Q8) {
        return 0U;
    }
    uint32_t out = ((uint32_t)(q8 - (int32_t)BAR_LOG_LO_Q8) * 255UL) /
                   (uint32_t)(BAR_LOG_HI_Q8 - BAR_LOG_LO_Q8);
    if (out > 255UL) {
        out = 255UL;
    }
    if (out <= BAR_CONTRAST_LO) {
        return 0U;
    }
    out = ((out - BAR_CONTRAST_LO) * 255UL) /
          (uint32_t)(BAR_CONTRAST_HI - BAR_CONTRAST_LO);
    return (out > 255UL) ? 255U : (uint8_t)out;
}

void app_spectrum_bar_update(uint16_t raw, ws2812_palette_t palette,
                             uint32_t now_ms, uint8_t brightness_pct)
{
    uint8_t di = tone_index(brightness_pct);

    /* 帧间隔(ms): 所有时间常数按 dt 积分, 帧率波动时速度不变 */
    int32_t dt = (int32_t)(now_ms - s_bar_last_ms);
    s_bar_last_ms = now_ms;
    if (dt <= 0) {
        dt = 1;
    } else if (dt > 100) {
        dt = 100;
    }

    /* 1) 3 帧中值滤波去尖峰 */
    uint16_t med = median3(s_bar_prev2, s_bar_prev1, raw);
    s_bar_prev2 = s_bar_prev1;
    s_bar_prev1 = raw;

    /* 2) 噪声门(双阈值+保持时间): 防止底噪附近闪烁
     *    开: raw > floor+HYST; 关: raw < floor-HYST 且持续 GATE_HOLD_MS */
    if (!s_bar_gate_open) {
        if ((uint32_t)med > ((uint32_t)BAR_NOISE_FLOOR + BAR_GATE_HYST)) {
            s_bar_gate_open = true;
            s_bar_gate_hold_ms = 0U;
        }
    } else if ((uint32_t)med < ((uint32_t)BAR_NOISE_FLOOR - BAR_GATE_HYST)) {
        s_bar_gate_hold_ms += (uint32_t)dt;
        if (s_bar_gate_hold_ms >= BAR_GATE_HOLD_MS) {
            s_bar_gate_open = false;
            s_bar_gate_hold_ms = 0U;
        }
    } else {
        s_bar_gate_hold_ms = 0U;
    }

    uint32_t sig = 0U;
    if (s_bar_gate_open) {
        sig = ((uint32_t)med > BAR_NOISE_FLOOR) ?
              ((uint32_t)med - BAR_NOISE_FLOOR) : 0U;
        if (sig < BAR_DEADZONE) {
            sig = 0U;
        }
    }
    uint16_t target = (uint16_t)bar_log_level(sig);

    /* 3) 非对称一阶包络(按 dt 的时间常数, 与帧率无关): 快起 10ms / 慢落 130ms */
    {
        int32_t tau = (target >= s_bar_level) ? (int32_t)BAR_ATTACK_TAU_MS
                                             : (int32_t)BAR_RELEASE_TAU_MS;
        int32_t diff = (int32_t)target - (int32_t)s_bar_level;
        int32_t step = (diff * dt) / (tau + dt);
        if ((step == 0) && (diff != 0)) {
            step = (diff > 0) ? 1 : -1;
        }
        int32_t lv = (int32_t)s_bar_level + step;
        if (lv < 0) { lv = 0; }
        if (lv > 255) { lv = 255; }
        s_bar_level = (uint8_t)lv;
    }

    /* 4) 柱高(Q8 圈单位)与峰值环: 顶到柱顶后先保持 PEAK_HOLD_MS,
     *    再以重力恒加速度下落; 落到柱顶即停 */
    int32_t h_q8 = (int32_t)s_bar_level * (int32_t)ROWS;   /* 0..3570 */
    if (h_q8 >= s_bar_peak_q8) {
        s_bar_peak_q8 = h_q8;
        s_bar_vel_q8 = 0;
        s_bar_peak_hold_ms = 0U;
    } else if (s_bar_peak_hold_ms < BAR_PEAK_HOLD_MS) {
        s_bar_peak_hold_ms += (uint32_t)dt;
    } else {
        s_bar_vel_q8 += (int32_t)((BAR_GRAVITY_Q8 * dt) / 1000);
        s_bar_peak_q8 -= (int32_t)((s_bar_vel_q8 * dt) / 1000);
        if (s_bar_peak_q8 <= h_q8) {
            s_bar_peak_q8 = h_q8;
            s_bar_vel_q8 = 0;
            s_bar_peak_hold_ms = 0U;
        }
    }
    int32_t peak_ring = s_bar_peak_q8 >> 8;
    if (peak_ring >= (int32_t)ROWS) {
        peak_ring = (int32_t)ROWS - 1;
    }

    /* 3) 渲染: 每圈 6 颗同色同亮(彩色配色沿高度取色, 与常亮一致) */
    ws2812_clear();
    bool colorful = ws2812_palette_is_colorful(palette);
    for (uint8_t r = 0U; r < ROWS; r++) {
        uint8_t cr = 0U, cg = 0U, cb = 0U;
        if (colorful) {
            ws2812_palette_color(palette, r, ROWS, 0U, &cr, &cg, &cb);
        } else {
            ws2812_palette_rgb(palette, &cr, &cg, &cb);
        }
        uint8_t lvl = 0U;
        int32_t r_base = (int32_t)r * 256;
        if (h_q8 > r_base) {
            /* 柱体亮度: 音量幅度 x 底部暗顶部亮渐变, 顶圈按亚级占比压暗 */
            uint32_t grad = BAR_GRAD_BOTTOM +
                            ((uint32_t)(BAR_GRAD_TOP - BAR_GRAD_BOTTOM) * r) /
                            (ROWS - 1U);
            uint32_t v = ((uint32_t)s_bar_level * grad) / 255U;
            int32_t room = h_q8 - r_base;
            if (room < 256) {
                v = (v * (uint32_t)room) / 256U;
            }
            lvl = (v > 255UL) ? 255U : (uint8_t)v;
        }
        if ((int32_t)r == peak_ring && s_bar_peak_q8 >= 64) {
            lvl = 255U;   /* 峰值环绕圈满亮(同列色, 无白点) */
        }
        if (lvl == 0U) {
            continue;
        }
        lvl = s_tone_tab[di][lvl];
        if (lvl == 0U) {
            continue;
        }
        uint8_t k = ws2812_gamma_encode(lvl);
        uint8_t orr = (uint8_t)(((uint16_t)cr * k) / 255U);
        uint8_t og = (uint8_t)(((uint16_t)cg * k) / 255U);
        uint8_t ob = (uint8_t)(((uint16_t)cb * k) / 255U);
        uint16_t idx = (uint16_t)((uint16_t)r * WS2812_PER_TURN);
        for (uint8_t p = 0U; p < WS2812_PER_TURN; p++) {
            ws2812_set_pixel((uint16_t)(idx + p), orr, og, ob);
        }
    }
}

/* ===================== 频谱3: 6 频段重力球 (Gravfreq) =====================
 * 参考 WLED Gravfreq/Gravimeter: 每个频段(列)有一颗球, 频段能量把球顶到
 * 对应高度; 能量回落后球在重力下自由落体, 触底按恢复系数弹跳几次后停下。
 *   受力: 能量 >= 球高时直接顶起(y=h, v=0);
 *         否则 v += g*dt, y -= v*dt, 撞底反弹 v = -v*e。
 *   余晖: 每格按 dt 指数衰减(τ≈101ms, 原 34.3Hz 下每帧 x0.75 的等效值),
 *         球所在格覆写满亮, 形成与帧率无关的下落拖尾。
 *   亮度: 球在空中固定较亮(200+), 落地后随该频段能量变暗直至熄灭。
 *   颜色: 彩色配色按列(b)沿色环取色(与频谱1一致), 白光配色用色温。
 * 物理参数(14 圈): g=80 圈/s^2 -> 顶落到底约 0.59s; 恢复系数 0.45
 * -> 第一次弹起约 2.6 圈, 第二次约 0.5 圈。
 */
#define GRAV_G_Q8       20480L     /* g = 80 圈/s^2 (Q8) */
#define GRAV_BOUNCE_NUM 116U       /* 恢复系数 116/256 ≈ 0.45 */
#define GRAV_STOP_Q8    60L        /* 触底速度低于此值(≈0.23圈/s)即停 */
#define GRAV_TRAIL_TAU_MS 101U     /* 余晖衰减时间常数(ms): 与旧 34.3Hz 每帧 x0.75 等效, 按 dt 积分 */

static int32_t  s_grav_y[BANDS];       /* 球高度 Q8 圈 (0..(ROWS-1)*256) */
static int32_t  s_grav_v[BANDS];       /* 球速度 Q8 圈/s, 向下为正 */
static uint8_t  s_grav_trail[ROWS][BANDS]; /* 余晖缓冲 [行][列] */
static uint32_t s_grav_last_ms;

void app_spectrum_grav_init(void)
{
    for (uint8_t b = 0U; b < BANDS; b++) {
        s_grav_y[b] = 0;
        s_grav_v[b] = 0;
    }
    memset(s_grav_trail, 0, sizeof(s_grav_trail));
    s_grav_last_ms = 0U;
}

void app_spectrum_grav_update(const uint16_t *bands, uint16_t band_count,
                              ws2812_palette_t palette, uint32_t now_ms,
                              uint8_t brightness_pct)
{
    uint8_t di = tone_index(brightness_pct);

    int32_t dt = (int32_t)(now_ms - s_grav_last_ms);
    s_grav_last_ms = now_ms;
    if (dt <= 0) {
        dt = 1;
    } else if (dt > 100) {
        dt = 100;
    }

    /* 1) 逐频段电平(与频谱1相同的成熟信号链) */
    band_levels_update(bands, band_count, now_ms);

    /* 2) 余晖衰减: 按 dt 积分(一阶指数衰减), 200Hz 下拖尾时长与旧 34Hz 一致;
     *    旧实现每帧固定 x0.75, 帧率提高 6 倍后拖尾只剩 ~15ms, 观感上拖尾消失 */
    for (uint8_t r = 0U; r < ROWS; r++) {
        for (uint8_t b = 0U; b < BANDS; b++) {
            uint32_t v = s_grav_trail[r][b];
            if (v != 0U) {
                uint32_t d = (v * (uint32_t)dt) / GRAV_TRAIL_TAU_MS;
                if (d == 0U) {
                    d = 1U;
                }
                v = (v > d) ? (v - d) : 0U;
                s_grav_trail[r][b] = (uint8_t)v;
            }
        }
    }

    const int32_t y_max = (int32_t)(ROWS - 1U) * 256;

    /* 3) 物理: 能量顶起 / 重力下落 + 弹性碰撞, 并写入余晖 */
    for (uint8_t b = 0U; b < BANDS; b++) {
        int32_t h_q8 = ((int32_t)s_level[b] * y_max) / 255;
        int32_t y = s_grav_y[b];
        int32_t v = s_grav_v[b];

        if (h_q8 >= y) {
            y = h_q8;          /* 能量把球顶到对应高度 */
            v = 0;
        } else {
            v += (int32_t)((GRAV_G_Q8 * dt) / 1000);
            y -= (int32_t)((v * dt) / 1000);
            if (y <= 0) {
                y = -y;
                v = -((v * (int32_t)GRAV_BOUNCE_NUM) / 256);
                if ((v < GRAV_STOP_Q8) && (v > -GRAV_STOP_Q8)) {
                    y = 0;
                    v = 0;
                }
            }
            if (y > y_max) {
                y = y_max;
                v = 0;
            }
        }
        s_grav_y[b] = y;
        s_grav_v[b] = v;

        /* 球亮度: 空中保持可见(>=200), 贴近底部后随能量变暗直至熄灭 */
        uint8_t bri = s_level[b];
        if (y > 16) {
            if (bri < 200U) {
                bri = 200U;
            }
        }
        if (bri > 0U) {
            uint8_t r0 = (uint8_t)(y >> 8);
            uint8_t frac = (uint8_t)(y & 255);
            if (r0 >= ROWS) {
                r0 = (uint8_t)(ROWS - 1U);
            }
            if (s_grav_trail[r0][b] < bri) {
                s_grav_trail[r0][b] = bri;
            }
            if ((frac > 0U) && ((uint8_t)(r0 + 1U) < ROWS)) {
                uint8_t b2 = (uint8_t)(((uint16_t)bri * frac) / 256U);
                if (s_grav_trail[r0 + 1U][b] < b2) {
                    s_grav_trail[r0 + 1U][b] = b2;
                }
            }
        }
    }

    /* 4) 渲染: 每列一种颜色, 格亮度经该亮度档 tone 曲线后 gamma 编码 */
    ws2812_clear();
    bool colorful = ws2812_palette_is_colorful(palette);
    uint8_t base_r = 0U, base_g = 0U, base_b = 0U;
    if (!colorful) {
        ws2812_palette_rgb(palette, &base_r, &base_g, &base_b);
    }
    for (uint8_t b = 0U; b < BANDS; b++) {
        uint8_t cr = base_r, cg = base_g, cb = base_b;
        if (colorful) {
            ws2812_palette_color(palette, b, BANDS, 0U, &cr, &cg, &cb);
        }
        for (uint8_t r = 0U; r < ROWS; r++) {
            uint8_t lvl = s_grav_trail[r][b];
            if (lvl == 0U) {
                continue;
            }
            lvl = s_tone_tab[di][lvl];
            if (lvl == 0U) {
                continue;
            }
            uint8_t k = ws2812_gamma_encode(lvl);
            uint8_t out_r = (uint8_t)(((uint16_t)cr * k) / 255U);
            uint8_t out_g = (uint8_t)(((uint16_t)cg * k) / 255U);
            uint8_t out_b = (uint8_t)(((uint16_t)cb * k) / 255U);
            uint16_t idx = (uint16_t)((uint16_t)r * WS2812_PER_TURN + b);
            ws2812_set_pixel(idx, out_r, out_g, out_b);
        }
    }
}
