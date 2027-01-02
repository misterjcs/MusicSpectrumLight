/* app_spectrum.c — 频谱1(瀑布) / 频谱2(6 根分频段柱) / 频谱3(重力球) / 响度(时域 RMS 单柱)
 * 频谱1: 6 频段 × 16 行时间滚动瀑布图 (v4.12.0, v4.23.0 扩展到 16 行)
 *
 * 物理拓扑: 细高圆柱外壁螺旋缠绕 16 圈、每圈 6 颗 (96 颗)。
 *   idx = ring * 6 + pos,  ring=0(底)..15(顶),  pos=0..5(绕柱一周)。
 * 瀑布图映射:
 *   同一 pos 跨 16 圈在同一竖直母线上 -> 6 列 = 6 个对数频段(低->高),
 *   16 圈 = 时间历史(ring0 最新、向上依次变旧); 每 WATERFALL_STEP_MS
 *   整体上移一行并把当前 6 个频段电平写入 ring0。
 *   颜色: 彩色配色按列(pos)沿色环取色, 白光配色用色温; 亮度 = 该格电平。
 *
 * 每频段信号链(与 v4.11 单柱相同, 逐频段独立):
 *   FFT 频段平均 + 粉噪补偿 -> 3 帧中值滤波去尖峰 -> 减底噪基线
 *   -> 逐段增益均衡(高频段能量天然小) -> 自适应量程对数映射(v4.23.1 前为固定量程)
 *   -> 快起慢落平滑 -> 0..255 电平。
 *   亮度经 ws2812_gamma_encode() 反查 gamma 表, 视觉线性。
 * v4.13.0: 移除会抹平动态的前向压缩器, 改用分段增益 + sqrt(4*sig) 固定刻度,
 *          使 0..16000 的信号跨越 0..255 的完整亮度区间。
 * v4.23.1: 按实灯观感改为自适应量程(autoGain): 大音量不再顶满常亮、
 *          小音量自动收窄量程保持可见, 详见下方 ADP_* 注释。 */
#include <string.h>
#include "board_config.h"
#include "ws2812.h"
#include "app_spectrum.h"
#include "spectrum_tone_table.inc"

#define BANDS            CFG_FFT_BANDS        /* 6 个频段 = 6 列 */
#define ROWS             WS2812_RINGS         /* 16 行 = 时间历史 */

/* 实测安静环境各频段 raw(频段内 bin 平均 x 粉噪权重):
 *   底->高约 1k~5k / 0.6k~1.7k / 0.2k~2k / 0.1k~0.8k / 50~300 / 15~40,
 *   低频受环境隆隆声影响大, 高频底噪很小, 因此按频段分别设门限。 */
static const uint16_t s_noise_floor[BANDS] = {
    2800U, 1500U, 1500U, 850U, 350U, 100U
};
#define LOG_FLOOR_SIG    64U        /* 死区: 低于此值的残余底噪直接归零 */
/* v4.23.1: 原固定量程 800~20000 + 对比度拉伸在实际使用中暴露两个问题——
 *   频谱1 音量大时各频段全部顶到上限(常亮没变化); 频谱2 人声频段取 97 个 bin
 *   平均、峰值被稀释, 大声顶不满且柱体卡在中段没层次。
 * 改为自适应量程(参考 audioMotion-analyzer autoGain / WLED AGC):
 *   跟踪一个慢衰减峰值电平, 把 [下限, 峰值] 映射到 0..240(留余量给突发)。
 * v4.23.2: 实灯读 RAM 定位回归——快上(τ=150ms)会让峰值贴着持续信号走,
 *   信号≈峰值 -> 映射恒 240 -> 仍然全亮。改为真峰值保持: 瞬时上跳、慢速回落,
 *   峰值代表"最近几秒的最响", 当前声音在它下方波动, 层次自然保留;
 *   且 6 频段改用共享峰值(取全频段最大), 保留低频亮/高频暗的自然频谱倾斜。
 * v4.23.3: 实灯复测仍"基本都亮", 读 RAM: 电平常年 95~200 —— 根因是映射
 *   下限固定(800)远低于持续音乐能量(几千), 任何声音都映射到中高亮度。
 *   改为相对峰值门限: 低于最近峰值的 1/6 视为背景直接熄灭, 映射区间
 *   [峰值/6, 峰值] -> 0..240 —— 经典频谱观感: 只有接近"最近最响"的声音
 *   点亮, 中等偏暗, 弱信号熄灭, 安静时不放大底噪。 */
#define ADP_RELEASE_TAU_MS 3000U    /* 峰值慢速回落(音乐间隙量程缓慢收窄) */
/* 量程释放(v4.24.0 曾引入"双速释放", v4.24.1 按实灯反馈撤回): 双速指
 * 信号 < 峰值 x0.25 时把 3s 慢释放改成 800ms 快释放, 目的是让音量骤降后 1~2 秒收拢。
 * 实灯反馈频谱1/3 明显变抖: 它们是 6 频段**共享**一个峰值, fmax 只要在 峰值x0.25
 * 附近来回波动(音乐起伏的常态), 释放速度就在 3s/800ms 之间反复切换 -> 峰值忽快忽慢
 * -> 映射窗口 [峰值/3, 峰值] 整体抖 -> 6 列亮度同时闪。响度/频谱2 是**独立**量程
 * (每根柱自己的峰值), 不存在这种耦合, 因此双速对它们无副作用。
 * 结论: 频谱1/3 恒用 3s 慢释放(下面的 rel_tau_ms 不再分支); 双速宏只留给 bar_ch_update。 */
#define BAR_FAST_REL_RATIO_Q8  64U   /* sig < 峰值 x0.25 时启用快速释放(仅响度/频谱2) */
#define BAR_FAST_RELEASE_TAU_MS 800U /* 快速释放时间常数(ms, 仅响度/频谱2) */
#define ADP_PEAK_MIN       2500U    /* 量程下限: 安静时不放大底噪 */
#define ADP_PEAK_MAX       60000U   /* 量程上限: 65535 满幅内留余量 */
#define ADP_HEADROOM       240U     /* 峰值映射目标(0..255), 留突发余量 */
/* v4.23.11: 门限 1/6 -> 1/3——宽频音乐(各频段能量都接近峰值)下 1/6 门限
 * 全部放行导致整柱常亮, 收紧后弱频段更早压灭、强频段之间拉得更开 */
#define ADP_REL_FLOOR      3U       /* 相对门限: 低于最近峰值的 1/3 直接熄灭 */
#define ADP_MIN_SPAN_Q8    768U     /* 映射最小跨度 3 个八度(量程落到下限时仍保留刻度, 防陡峭放大底噪) */
#define ADP_DEADZONE       64U      /* 低端死区: 映射值低于此直接归零(安静时不亮) */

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

#define WATERFALL_STEP_MS 55U       /* 每行滚动间隔: 16 行 ≈ 0.88s 历史 */
/* 基础亮灯(v4.23.13): 底圈(最新一行)6 颗始终保持不低于此亮度(约 20%),
 * 与频谱2/3 口径一致; 该行有电平时取较大者 */
#define WATERFALL_IDLE_GLOW 50U

static uint8_t  s_level[BANDS];          /* 各频段 0..255 平滑电平 */
static uint16_t s_prev1[BANDS];          /* 中值滤波前 1 帧 */
static uint16_t s_prev2[BANDS];          /* 中值滤波前 2 帧 */
static uint32_t s_peak_scale;            /* 共享自适应量程峰值(全频段最大) */
static uint8_t  s_hist[ROWS][BANDS];     /* 瀑布历史: [行][列], 行0=最新 */
static uint32_t s_last_step_ms;          /* 上次滚动时刻 */
static uint32_t s_level_last_ms;         /* band_levels_update 上次调用时刻(按 dt 积分) */
static bool     s_level_primed;          /* band_levels_update 是否已跑过首帧 */
/* 频谱1 渲染缓存: 瀑布每 WATERFALL_STEP_MS 才产生新行, 中间帧画面与上一帧完全相同,
 * 记录上次渲染的亮度档/配色即可判断"画面是否真的变了"(见 app_spectrum_update) */
static bool     s_draw_valid;            /* 是否已渲染过至少一帧 */
static uint8_t  s_draw_di;               /* 上次渲染用的亮度档 */
static ws2812_palette_t s_draw_palette;  /* 上次渲染用的配色 */

/* Q8 定点 log2: 用于把电平/峰值换到对数刻度。
 * x==0 必须先挡掉: 下面的归一化循环 `while (x < 256) x <<= 1` 对 0 恒真,
 * 会死循环 -> 主循环卡死 -> 看门狗复位 -> 连续 3 次进 SAFE 限亮, 极难排查。
 * 当前所有调用点都有前置保护(sig < 64 早退 / 量程下限 700), 但那只是巧合,
 * 任何一次参数调整都可能踩到。返回 0 让调用方按"低于任何门限"处理。 */
static uint32_t log2_q8(uint32_t x)
{
    if (x == 0U) {
        return 0U;
    }
    int16_t e = 0;
    while (x >= 512U) {
        x >>= 1;
        e++;
    }
    while (x < 256U) {
        x <<= 1;
        e--;
    }
    return (uint32_t)(((int32_t)e + 8) * 256 + (int32_t)s_log2_tab[x - 256U]);
}

/* 自适应量程对数映射: sig -> 0..255, [lo_q8, hi_q8] 铺到 0..ADP_HEADROOM。
 * lo_q8 为相对峰值门限(峰值/3, 对数刻度)——低于它的视为背景熄灭;
 * 跨度不足 ADP_MIN_SPAN_Q8 时按最小跨度展开(安静时量程落到下限也不会
 * 陡峭放大底噪), 低端加死区。 */
static uint8_t log_level_adp(uint32_t sig, uint32_t lo_q8, uint32_t hi_q8)
{
    if (sig < LOG_FLOOR_SIG) {
        return 0U;
    }
    uint32_t q8 = log2_q8(sig);
    if (q8 <= lo_q8) {
        return 0U;
    }
    if (hi_q8 < lo_q8 + ADP_MIN_SPAN_Q8) {
        hi_q8 = lo_q8 + ADP_MIN_SPAN_Q8;
    }
    uint32_t out = ((q8 - lo_q8) * (uint32_t)ADP_HEADROOM) / (hi_q8 - lo_q8);
    if (out > 255UL) {
        out = 255UL;
    }
    if (out < ADP_DEADZONE) {
        return 0U;
    }
    return (uint8_t)out;
}

/* 自适应量程峰值跟踪: 瞬时上跟(真峰值保持) + 慢速回落(默认 τ=3s, 由调用方传入),
 * 钳位在 [pk_min, PEAK_MAX]。峰值 = 最近几秒的最大声;
 * pk_min 由调用方传入(频谱1/3 用 ADP_PEAK_MIN, 频谱2 用更低的
 * BAR_ADP_PEAK_MIN——小声人声时量程要能收缩到人声水平, 见 v4.23.16);
 * rel_tau_ms 为回落时间常数(信号远低于峰值时传更短的值, 见 BAR_FAST_REL_*) */
static uint32_t adp_peak_track(uint32_t pk, uint32_t sig, int32_t dt,
                               uint32_t pk_min, uint32_t rel_tau_ms)
{
    if (sig > pk) {
        pk = sig;
    } else {
        pk -= (pk * (uint32_t)dt) / rel_tau_ms;
    }
    if (pk < pk_min) {
        pk = pk_min;
    }
    if (pk > ADP_PEAK_MAX) {
        pk = ADP_PEAK_MAX;
    }
    return pk;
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
    s_peak_scale = ADP_PEAK_MIN;
    memset(s_hist, 0, sizeof(s_hist));
    s_last_step_ms = 0U;
    s_level_last_ms = 0U;
    s_level_primed = false;
    s_draw_valid = false;
    s_draw_di = 0U;
    s_draw_palette = PALETTE_RAINBOW;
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

/* 6 频段逐段信号链(频谱1/3 共用): 中值滤波 -> 减底噪 -> 增益均衡
 * -> 共享自适应量程峰值跟踪 + 对数映射(快起慢落包络按 dt, 与帧率无关),
 * 输出 0..255 到 s_level[] */
static void band_levels_update(const uint16_t *bands, uint16_t band_count,
                               uint32_t now_ms)
{
    /* 首帧(刚启动/刚切模式)按 1ms 计: last_ms 初值 0 会让 dt 虚高到钳位上限 100ms,
     * 使包络首帧就跳 74% 目标值(频谱1/3 切换瞬间整体亮一帧) */
    int32_t dt;
    if (!s_level_primed) {
        s_level_primed = true;
        dt = 1;
    } else {
        dt = (int32_t)(now_ms - s_level_last_ms);
        if (dt <= 0) {
            dt = 1;
        } else if (dt > 100) {
            dt = 100;
        }
    }
    s_level_last_ms = now_ms;

    /* 第一遍: 逐频段中值滤波/减底噪/增益, 得到 sig_scaled[] */
    uint32_t sig_scaled[BANDS];
    for (uint8_t b = 0U; b < BANDS; b++) {
        uint16_t raw = ((bands != NULL) && (b < band_count)) ? bands[b] : 0U;
        uint16_t med = median3(s_prev2[b], s_prev1[b], raw);
        s_prev2[b] = s_prev1[b];
        s_prev1[b] = (uint16_t)raw;

        uint32_t floor = (uint32_t)s_noise_floor[b];
        uint32_t sig = ((uint32_t)med > floor) ? ((uint32_t)med - floor) : 0U;
        sig_scaled[b] = (sig * (uint32_t)s_band_gain[b]) / 100U;
    }

    /* 共享量程峰值: 取全频段最大值做真峰值保持(瞬时上跳/慢速回落)。
     * 共享而不是逐频段独立, 保留低频亮/高频暗的自然频谱倾斜,
     * 避免"每列都映射到自己量程顶部"导致的整柱均匀常亮。
     * v4.24.1: 释放恒用 3s —— 双速释放会让共享峰值在 3s/800ms 间反复切换,
     * 实灯表现为频谱1/3 整体抖动(见 BAR_FAST_REL_* 注释)。 */
    uint32_t fmax = sig_scaled[0];
    for (uint8_t b = 1U; b < BANDS; b++) {
        if (sig_scaled[b] > fmax) {
            fmax = sig_scaled[b];
        }
    }
    s_peak_scale = adp_peak_track(s_peak_scale, fmax, dt, ADP_PEAK_MIN,
                                  ADP_RELEASE_TAU_MS);
    uint32_t hi_q8 = log2_q8(s_peak_scale);
    /* 相对峰值门限: 低于最近峰值 1/3 的声音视为背景, 映射输出 0 */
    uint32_t lo_q8 = log2_q8(s_peak_scale / ADP_REL_FLOOR);

    /* 第二遍: 映射 + 非对称包络(快起慢落) */
    for (uint8_t b = 0U; b < BANDS; b++) {
        uint16_t target = (uint16_t)log_level_adp(sig_scaled[b], lo_q8, hi_q8);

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

/* 绘制一个像素: 亮度档 tone 曲线 -> gamma 反查 -> 乘列色 -> 写入像素缓存
 * (频谱1/频谱2/频谱3/响度四条渲染路径共用, 避免同一段 tone+gamma+乘色写三遍) */
static void paint_pixel(uint16_t idx, uint8_t lvl, uint8_t di,
                        uint8_t cr, uint8_t cg, uint8_t cb)
{
    if (lvl == 0U) {
        return;
    }
    lvl = s_tone_tab[di][lvl];   /* 该亮度档的明暗对比曲线 */
    if (lvl == 0U) {
        return;
    }
    uint8_t k = ws2812_gamma_encode(lvl);
    ws2812_set_pixel(idx,
                     (uint8_t)(((uint16_t)cr * k) / 255U),
                     (uint8_t)(((uint16_t)cg * k) / 255U),
                     (uint8_t)(((uint16_t)cb * k) / 255U));
}

/* 返回值: 本次是否产生了新的显示内容(true = 已重绘并需要刷新灯带)。
 * 频谱1 的瀑布每 WATERFALL_STEP_MS(55ms) 才上移一行, 200Hz 内容帧里约 10/11 帧
 * 画面与上一帧完全相同 —— 旧实现每帧都重绘并重启一次整帧 DMA(发送约 2.7ms / 5ms,
 * 占空比过半), 既白耗 CPU, 又让 ws2812_is_busy() 频繁挡住 render_frame。
 * 节流后只有"新行 / 配色变化 / 亮度档变化 / 切换后首帧"才重绘刷新(约 18Hz),
 * 内容帧(200Hz)仍照常驱动 band_levels_update, 包络/峰值积分与帧率无关不受影响。 */
bool app_spectrum_update(const uint16_t *bands, uint16_t band_count,
                         ws2812_palette_t palette, uint32_t now_ms,
                         uint8_t brightness_pct)
{
    uint8_t di = tone_index(brightness_pct);

    /* 1) 逐频段处理 */
    band_levels_update(bands, band_count, now_ms);

    /* 2) 到时间步: 历史整体上移一行, 新电平写入 ring0
     *    用累加保持固定节拍(不随调用抖动), 落后超过 2 步时直接对齐, 避免连补多行 */
    bool stepped = false;
    if ((now_ms - s_last_step_ms) >= WATERFALL_STEP_MS) {
        stepped = true;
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

    /* 画面内容未变(未到步进、配色/亮度档也没变): 跳过重绘与刷新, 等下一个步进 */
    if (!stepped && s_draw_valid && (di == s_draw_di) && (palette == s_draw_palette)) {
        return false;
    }
    s_draw_valid = true;
    s_draw_di = di;
    s_draw_palette = palette;

    /* 3) 渲染 6x16 瀑布: 列=频段(颜色), 行=时间(从底到顶变旧) */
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
            /* 基础亮灯(v4.23.13): 底圈(最新一行)始终保持不低于
             * WATERFALL_IDLE_GLOW 的微亮, 有电平时取较大者 */
            if ((r == 0U) && (lvl < WATERFALL_IDLE_GLOW)) {
                lvl = WATERFALL_IDLE_GLOW;
            }
            if (lvl == 0U) {
                continue;
            }
            /* 越旧的行衰减(v4.23.11 斜率 5->8 加强, 顶部约 0.53x):
             * 竖向渐变更明显, 宽频音乐下整柱不至于均匀常亮 */
            if (r > 0U) {
                lvl = (uint8_t)(((uint16_t)lvl * (255U - 8U * r)) / 255U);
                if (lvl == 0U) {
                    continue;
                }
            }
            paint_pixel((uint16_t)((uint16_t)r * WS2812_PER_TURN + b),
                        lvl, di, cr, cg, cb);
        }
    }
    return true;
}

/* ===================== 柱体通道: 一根柱的完整算法(通用) =====================
 * 响度模式(单柱, 全环宽)与频谱2(6 根分频段柱)共用同一套单柱算法, 只是信号
 * 源不同: 响度模式喂时域 RMS(免 FFT, Parseval 定理下与全频段能量等价),
 * 频谱2 每根柱喂一个 FFT 频段(一圈 6 颗 = 6 根竖直母线, 各自独立状态)。
 * 算法链(v4.23.1~16 实灯迭代定型):
 *   3 帧中值滤波 -> 噪声门(双阈值+保持) -> 减底噪 -> 残差死区 -> 增益
 *   -> 独立自适应量程(真峰值保持/慢落, 下限 700 保证小声人声可见)
 *   -> 对数映射 [峰值/4, 峰值] -> 低端迟滞(70 亮/40 灭) -> 包络(上升 80ms / 下降 200ms)
 *   -> 峰值环(顶起/保持 250ms/重力下落)。
 * 渲染: 底暗顶亮渐变(168->255), 底圈始终保持约 20% 基础亮灯, 峰值环满亮。
 * 峰值环: v4.23.4 曾移除, v4.23.7 应用户要求恢复, v4.23.16 定版保留。
 */
#define BAR_DEADZONE      24U        /* 残差死区 */
/* 单柱用 log2 定点映射(而非 sqrt 固定刻度): 响度变化是 dB 关系, sqrt 在
 * sig≈4000(约 raw 5100) 就顶满 255, 持续大声时整柱常亮在顶部看不出变化;
 * 对数映射把小声到大声铺满量程, 音量再大也还有余量, 强弱起伏始终可见。 */
#define BAR_LOG_FLOOR     64U        /* 死区: 低于此值直接归零 */
#define BAR_MIN_SPAN_Q8   512U       /* 映射最小跨度 2 个八度(v4.23.8 收窄: 同样的信号变化映射出更大的柱体起伏) */
/* 低端迟滞(v4.23.4): 未点亮需映射值 >70 才亮, 已点亮回落到 <40 才熄灭——
 * 硬死区在门限附近来回穿越会造成整柱 0<->亮 突变闪烁, 迟滞消除;
 * v4.23.16: 点亮阈值 90->70, 小声人声更易起柱 */
#define BAR_OUT_ON        70U        /* 点亮阈值(v4.23.16: 90->70) */
#define BAR_OUT_OFF       40U        /* 熄灭阈值(仅已点亮时生效) */
#define BAR_GRAD_BOTTOM   168U       /* 柱体底部亮度(满幅时 0.66x) */
#define BAR_GRAD_TOP      255U       /* 柱体顶部亮度 */
#define BAR_IDLE_GLOW     50U        /* 基础亮灯: 柱体全灭时底圈微亮(约 20% 亮度, v4.23.8 加大) */
/* 单柱相对门限(v4.23.8): 低于最近峰值 1/4 视为背景(频谱1 为 1/3)——
 * 门限更高 + 跨度收窄, 鼓点/人声起落的柱体跳动幅度更大 */
#define BAR_REL_FLOOR     4U
/* 柱体量程下限(v4.23.16): 原沿用 ADP_PEAK_MIN=2500, 但小声人声经频段平均
 * +底噪扣除后 sig 只剩约 100~400, 量程峰值被 2500 托底收缩不到人声水平 ->
 * 映射下限 2500/4=625 恒大于 sig, 柱体全灭只剩基础亮灯。降至 700:
 * 安静人声(sig 300~600)映射到约 36%~84% 高度, 正常起柱; 大声音乐不受影响 */
#define BAR_ADP_PEAK_MIN  700U
/* ---- 参考成熟方案(VU/PPM 表、ESP32-SpectrumAnalyzer、audioMotion)的信号处理 ---- */
/* v4.23.5: 包络改对称, 起跳/回落同速; v4.23.9: 400ms -> 200ms,
 * 实灯反馈"变化大一点"——降低时间常数让柱体升降更快、跟随感更强。
 * v4.24.0: 改回非对称(上升 80ms / 下降 200ms)。对称 200ms 在实灯上表现为"所有阶段
 * 都迟钝"——起跳到 63% 要 200ms、90% 要 460ms(实测链路延迟预算里包络一项占绝对主导,
 * 其余环节合计仅约 54ms)。快起慢落是 VU/PPM 表的标准口径, 频谱1/3 一直用 35/180ms
 * 所以从不迟钝; 响度模式按同一口径改后确认跟手, 频谱2 与它共用 bar_ch_update,
 * 参数此前完全相同, 因此同样受益。回落保持 200ms: 再快会跟着音节抖动(120ms 实测过)。 */
#define BAR_TAU_UP_MS       80U      /* 包络上升(起跳)时间常数(ms), 按 dt 计算, 与帧率无关 */
#define BAR_TAU_DN_MS       200U     /* 包络下降(回落)时间常数(ms) */
#define BAR_GATE_HYST       180U     /* 噪声门迟滞: 开门 floor+180 / 关门 floor-180 */
/* v4.24.0: 关门延时 200ms -> 600ms。小声人声音节间隙只有 100~300ms, 200ms 会让噪声门
 * 在 0/1 间频繁切换, 柱体随音节断续落零(响度模式实测 level 在 0 <-> 118 之间跳);
 * 600ms 让音节间隙保持开门、柱体连续跟随, 人声停止后仍在 600ms 内落回底圈微亮。 */
#define BAR_GATE_HOLD_MS    600U     /* 噪声门关闭延时: 短暂低于下限仍保持开门 */
#define BAR_GATE_OPEN_MS    15U      /* 噪声门开门持续(频谱2): 需连续超阈值 15ms 才开 */
/* 响度模式开门持续(v4.24.1): 15ms -> 50ms -> 70ms。走路声是短促冲击(实测单次脚步
 * 连续超阈最长 105ms, 中位 25ms), 15ms 几乎形同虚设; 配合 LOUD_GATE_ABS_OPEN_MIN=5500
 * 后 70ms 可把 41s 走路数据的开门次数压到 0(见该宏注释的仿真表)。音乐是持续信号,
 * 代价只是起音多约 55ms(包络上升 80ms 本就主导观感)。 */
#define LOUD_GATE_OPEN_MS   70U      /* 噪声门开门持续(响度): 连续超阈值 70ms 才开 */
/* 峰值环(v4.23.7 恢复, 实灯 A/B 对比观感): 柱顶顶起, 保持后按重力自由落体 */
#define BAR_GRAVITY_Q8    2304L      /* 重力: 顶落到底(16 圈)约 1.9s, Q8 圈/s^2 */
#define BAR_PEAK_HOLD_MS  250U       /* 顶到柱顶后保持 250ms 再开始下落 */

/* ---- 响度模式自适应底噪(v4.24.0, 参考成熟方案) ----
 * 定值底噪(2800)在环境变化(开风扇/开窗/换房间)时必然失效, 改为在线跟踪:
 *   1) 最小统计法(Martin 2001 / WebRTC AGC2 NoiseFloorEstimator):
 *      每 250ms 子窗取一次最小值, 8 个子窗(2s)滑动最小 -> 天然忽略音乐瞬态;
 *   2) 无偏补偿 B_min: 最小值必然低于均值, 乘 150%(最小统计法典型 1.5~5);
 *   3) 非对称平滑(WebRTC AGC2 "instant decay + slow attack"): 底噪下降快(0.5s)、
 *      上升极慢(30s) —— 方向与 AGC 相反, 避免"音乐抬高底噪";
 *   4) 动态判定冻结上升(MCRA / WebRTC 旧版 VAD 的方差判据): 2s 内峰值起伏
 *      >1.5 倍视为"有信号", 期间底噪只许降不许升;
 *   5) 钳位 [800, 8000] 防跑飞(FastLED NoiseFloorTracker 的 minFloor/maxFloor)。
 * 实测标定: 安静环境 RMS 2100~2900, 大声音乐 13400~15500。 */
#define LOUD_FLOOR_WIN_MS       250U     /* 子窗长度 */
#define LOUD_FLOOR_WINS         8U       /* 子窗数: 2s 滑动窗 */
#define LOUD_FLOOR_BIAS_PCT     150U     /* B_min 无偏补偿(百分比) */
#define LOUD_FLOOR_FALL_TAU_MS  500U     /* 底噪下降时间常数(快) */
#define LOUD_FLOOR_RISE_TAU_MS  30000U   /* 底噪上升时间常数(极慢) */
#define LOUD_FLOOR_MIN          800U     /* 底噪下限 */
#define LOUD_FLOOR_MAX          8000U    /* 底噪上限 */
#define LOUD_FLOOR_INIT         2800U    /* 初始值(实测安静值), 2s 内被实测取代 */
#define LOUD_FLOOR_DYN_SHIFT    1U       /* 动态判定: 平均最小值 > 最小值 x1.5 视为有信号 */
#define LOUD_FLOOR_DROP_MIN     64U      /* 低于此值视为采集掉帧, 不参与底噪统计 */
/* 上升门控(v4.24.0 实测补强): 放音乐时底噪会缓慢爬升(实测 12s +151),
 * 原因是音乐间隙的个别子窗漏过"当前帧 > est x1.5"的冻结判据, 每漏一次抬 38,
 * 一首 4 分钟的歌会把底噪从 3300 抬到 6000+ -> 门限翻倍, 中等音量反而不亮。
 * 改为"子窗最小值接近当前底噪才允许上抬": 音乐中子窗最小值(约 10000)远高于
 * 底噪(约 3300), 直接冻结; 环境突变(开风扇/开窗)用兜底判据跟随——
 * 连续 LOUD_FLOOR_STEADY_WINS 个子窗都平稳(起伏 <=1.10, 稳态噪声特征;
 * 音乐有鼓点起伏, 实测子窗峰值/最小值 1.12~1.71)才允许突破限制上抬。 */
#define LOUD_FLOOR_NEAR_PCT     150U     /* 子窗最小值 <= 底噪 x1.5 视为"接近底噪" */
#define LOUD_FLOOR_STEADY_PCT   110U     /* 子窗内 峰值 <= 最小值 x1.10 视为平稳 */
#define LOUD_FLOOR_STEADY_WINS  40U      /* 连续平稳子窗数(40 x 250ms = 10s) */
/* 噪声门限 = 底噪 x 系数(oxideav adaptive_noise_gate margin / WLED squelch 口径):
 * 实测本房间环境 2s 窗内最小值 2000~3400、峰值 3600~5000, 底噪估计约 3300,
 * 取 x2.0 开门(约 6360~6680)可留出约 30% 余量, 安静时柱体不被噪声点亮。
 * v4.24.1 实灯反馈(走路声点亮 + 抬门限后小声音乐起柱变弱):
 *   1) 走路声(短促低频冲击)曾顶开原门限让柱体跟着脚步跳。尝试把幅度门限抬到
 *      x2.3 / 关门 x1.40, 结果**小声音乐起柱明显变弱** —— 实测小声音乐峰值只有
 *      6748~8518, 门限 6688 已贴近其下沿, 幅度方向没有余量了(v4.24.0 已踩过一次
 *      "门限把音乐自己锁死", 当时靠开门系数 130->110 才救回来)。
 *   2) 结论: 幅度门限**退回 x2.0 / x1.25**(小声音乐表现与 v4.24.0 一致),
 *      脚步声改由 LOUD_GATE_ABS_OPEN_MIN=5500(挡住底噪塌陷)+ LOUD_GATE_OPEN_MS=70ms
 *      共同抑制 —— 真正的根因是底噪估计塌陷, 见 LOUD_GATE_ABS_OPEN_MIN 注释。 */
#define LOUD_GATE_OPEN_PCT      200U     /* 开门门限 = 底噪 x2.0 (约 +6dB) */
#define LOUD_GATE_CLOSE_PCT     125U     /* 关门门限 = 底噪 x1.25 */
/* 噪声峰值包络(v4.24.0 实测补强): 最小统计法估出的是噪声"最安静瞬间"(实测底噪
 * 2196~2334), 而本房间环境噪声的峰值高达 4300~4570 —— 开门门限 底噪x2.0≈4400
 * 正好压在噪声峰值线上, 噪声瞬态就能顶开门; 关门门限 底噪x1.25≈2750 又低于噪声
 * 典型值(2800~3000), 门一旦被顶开就再也关不上 -> 无音乐时柱体仍被噪声点亮
 * (实测 30/30 帧门全开, level 67~115)。
 * 增加"噪声峰值包络" peak_env = 2s 窗内各子窗最大值的均值, 门限同时参考它:
 *   开门 >= 包络 x1.30, 关门 >= 包络 x1.05, 噪声峰值再也顶不开门。
 * 学习时机: 只在"2s 窗看起来像环境噪声"(窗峰值均值 <= 底噪 x3.5)时学习;
 * 音乐期间窗内含响亮子窗, 均值远高于底噪 -> 整体冻结, 包络不会被音乐峰值顶高。
 * 上升快(0.5s), 包络上限 = 底噪 x2.5(与最小统计法底噪保持物理一致的量级)。
 * v4.24.0 实测补强: 下降原本也是 30s 极慢, 中等音量把包络顶高后切到小声人声,
 * 门限要几十秒才回落 -> 小声人声迟迟起不了柱(用户反馈"有一点延时")。
 * 改为: 上升 0.5s(环境变吵立刻跟上)、下降 2s 且**仅在噪声门关闭时**允许
 * (门开着说明有信号, 音乐间隙不能让包络回落造成门限抖动); 门关 600ms 后
 * 包络开始回落, 约 2~3 秒内门限降到位, 小声人声即可起柱。
 * v4.24.0 实测补强 2: 上限 x2.5 太宽——小声音乐也满足"窗峰值均值 <= 底噪 x3.5"
 * 的环境判据, 被当成环境噪声学习, 包络一路顶到上限 7950, 开门门限 = 7950x1.30
 * ≈ 10335, 而小声音乐实测 med 只有 2500~8500 -> **门限把音乐自己锁死**
 * (实测 30 帧里 17 帧落零, 包络 6376~7946 全程贴着上限)。
 * 收紧: 上限 250 -> 190(约 6040), 开门系数 130 -> 110, 环境判据 350 -> 250。
 * 安静时环境噪声峰值实测 4570、底噪 3180 -> 包络项 4570x1.10 = 5027 低于
 * 底噪x2.0 = 6360, 即安静环境下仍由底噪项主导(与修复前一致, 噪声仍点不亮);
 * 小声音乐峰值 6748~8518 高于 6360, 门可以正常打开。 */
#define LOUD_PEAK_ENV_AMB_PCT   250U     /* 窗峰值均值 <= 底噪 x2.5 才视为环境噪声(原 3.5 过宽) */
#define LOUD_PEAK_ENV_MAX_PCT   190U     /* 包络上限 = 底噪 x1.9(原 2.5 会把小声音乐锁死) */
#define LOUD_PEAK_ENV_RISE_TAU_MS  500U  /* 包络上升时间常数(环境变吵要立刻跟上) */
#define LOUD_PEAK_ENV_FALL_TAU_MS 2000U  /* 包络下降时间常数(仅门关闭时生效) */
#define LOUD_GATE_PEAK_OPEN_PCT  110U    /* 开门门限 >= 噪声峰值包络 x1.10(原 1.30) */
#define LOUD_GATE_PEAK_CLOSE_PCT 105U    /* 关门门限 >= 噪声峰值包络 x1.05 */
/* 噪声门绝对阈值兜底(v4.24.0): 自适应门限完全依赖底噪/包络两个估计值, 一旦它们被
 * 污染(例如底噪塌到 LOUD_FLOOR_MIN=800 -> 开门门限只剩 1600), 噪声就能顶开门且
 * 关门门限(1000)远低于噪声典型值 -> 门再也关不上。FastLED 的 NoiseFloorTracker
 * 踩过同类坑(PR #2322: 首样本把底噪初始化成当前电平, 导致持续大音量被永远判成静音),
 * 他们的结论是"静音判断要有绝对阈值, 自适应底噪只给检测器内部用"。
 * 这里给门限加一道绝对下限: 正常工作时自适应门限实测 5600~6800(开) / 3926~6087(关),
 * 这两个下限不参与也不改变现有行为, 只在估计值塌陷时接管。设 0 可关闭该保护。
 * v4.24.1 实测修正(走路声点亮的真正根因): 原下限 4000 **根本没起作用** ——
 * 逐帧实测(200Hz 全速采集 41s 走路数据)发现最小统计法把"脚步之间的安静瞬间"
 * 当成底噪: 子窗最小值低至 602~1148, 底噪估计从安静时的 2854 塌到 2058,
 * 自适应开门门限随之从 5708 塌到 4238, 而 4000 的下限设在 4238 之下, 形同虚设;
 * 脚步峰值 4000~8157 直接顶开门(41s 内开门 6 次 / 门开 1272 帧)。
 * 下限提到 5500, 正好卡在两个门限之间:
 *   安静时自适应门限 5708 > 5500 -> 下限不接管, 安静/小声音乐行为完全不变;
 *   走路时塌陷门限 4238 < 5500 -> 下限接管, 挡住脚步。
 * 离线仿真(同一份 41s 数据, 含 3 帧中值滤波 + 600ms 关门延时):
 *   原方案(abs=4000, open=50ms) 开门 6 次 / 1272 帧;
 *   abs=5500 + open=70ms        开门 0 次 / 0 帧。
 * 注: 只拉长开门时间(110ms)也能压到 0 次, 但会牺牲音乐起音 60ms, 不取。 */
#define LOUD_GATE_ABS_OPEN_MIN   5500U   /* 开门门限绝对下限(0 = 关闭该保护) */
#define LOUD_GATE_ABS_CLOSE_MIN  3500U   /* 关门门限绝对下限(0 = 关闭该保护) */
/* 响度模式关门延时(v4.24.0 实测): 小声人声下音节间隙只有 100~300ms, 原 200ms
 * 关门延时会让噪声门在 0/1 间频繁切换, 柱体随音节断续落零(实测 level 在
 * 0 <-> 118 之间跳)。加长到 600ms: 音节间隙保持开门, 柱体连续跟随;
 * 人声停止后仍在 600ms 内落回底圈微亮, 不会拖尾。频谱2 同步改为 600ms(BAR_GATE_HOLD_MS)。 */
#define LOUD_GATE_HOLD_MS       600U
/* 响度模式映射窗口(v4.24.0): 基准口径 = 原始单柱的 [峰值/4, 峰值] + 2 个八度跨度
 * (与 BAR_REL_FLOOR / BAR_MIN_SPAN_Q8 同值), 中低音量下柱体表现只由这两项决定。
 * 试参过程: 1/2 门限(1 个八度)偏人声音乐下 25%~65% 的帧落回基础亮灯; 1/3 门限
 * (1.58 个八度)落零消失但大音量下仍需额外处理; 最终回到 1/4 + 2 个八度。 */
#define LOUD_REL_FLOOR          4U       /* 窗口下限的基准位置: 峰值/4 */
#define LOUD_MIN_SPAN_Q8        512U     /* 基准跨度 2 个八度 */
/* 响度模式大音量优化(v4.24.0 第二轮: 滑动 min/max 归一化)
 * 问题: 持续大音量/压缩音乐下信号长期"贴着"量程峰值(实测 sig/峰值 0.87~0.99, 起伏
 * 只有约 0.5dB), 固定的 [峰值/4, 峰值] 只用到最顶端, 柱体钉在 13.5~15 圈, 下半截全空。
 * 做法: 参考社区经典的"滑动 min/max 归一化"(minLvlAvg/maxLvlAvg 慢速跟随 + 最小动态
 * 范围保证), 在量程峰值之外再跟踪一个"近期最小值" win_lo, 用 [win_lo, 峰值] 作映射
 * 窗口, 窗口自动贴合当前音乐的真实动态范围:
 *   - win_lo 下降 300ms / 上升 2s, 即"最近几秒出现过的最低电平";
 *   - 钳位在 [峰值/4, 峰值x0.84]: 下限保证中低音量(近期最小值本来就很低)时窗口退回
 *     基准的 [峰值/4, 峰值], 与优化前等价; 上限保证窗口至少 1/4 个八度(约 3dB),
 *     即"最小动态范围保证"——再窄就会把底噪起伏放大成满柱;
 *   - 窗口收窄时把输出下限从 0 抬到 LOUD_WIN_FLOOR_LEVEL: 收窄量 f 直接由窗口跨度算出
 *     (跨度 2 个八度 -> f=0, <= 1/4 个八度 -> f=1), 输出 = f*FLOOR + norm*(240 - f*FLOOR)。
 *     大音量下柱体在下限之上起伏, 既用满行程又不会整段落零; f=0 时输出 = norm*240, 与优化前一致。
 * 相比上一轮的"贴峰统计量 + 跨度收窄 + 输出曲线 + 半高下限"四件套: 不需要额外的统计量
 * 与混合系数, 窗口完全由实测的最小/最大决定, 行为更可预测。
 * 频谱2 六根柱(trk == NULL)不启用, 仍用固定的 [峰值/4, 峰值]。 */
#define LOUD_WIN_FALL_TAU_MS    300U     /* 窗口下限下降时间常数(ms): 实测 300ms 比 800ms 行程更大(4.7 vs 4.0 圈),
                                         * 因为下限跟得越紧, 信号占窗口的比例越高 */
#define LOUD_WIN_RISE_TAU_MS    2000U    /* 窗口下限上升时间常数(ms) */
#define LOUD_WIN_LO_MAX_PCT     84U      /* 窗口下限上限 = 峰值 x0.84 -> 最小跨度 1/4 个八度 */
#define LOUD_WIN_SPAN_MIN_Q8    64U      /* 窗口最小跨度 1/4 个八度(约 3dB), 收窄量 f=1 的对应值 */
#define LOUD_WIN_FLOOR_LEVEL    64U      /* 窗口完全收窄时的输出下限: 4 圈。实测 128(半高/8 圈)
                                         * 把输出压进 [128,240], 理论最大行程只剩 7 圈, 大音量
                                         * 实测只用到 3.3~4.7 圈; 降到 64 后可用行程 11 圈 */
/* 响度模式包络(v4.24.0): 试参链 对称120ms(贴鼓点但跟着音节抖) -> 200ms -> 300ms
 * (段落感强但起跳偏肉) -> 非对称 200ms 升/300ms 降 -> 对称 200ms。
 * 实测帧率 199.8Hz、零溢出, 采集链路无异常; 但用户反馈"所有阶段都有延时"——
 * 延迟预算: RMS 窗 29ms + 中值 5ms + 开门持续 15ms + 渲染 5ms ≈ 54ms, 而包络
 * 200ms 时间常数要 200ms 才到 63%、460ms 才到 90%, 占绝对主导。
 * 之前两次试参方向都不对: 120ms 是"对称"(下降也快 -> 跟着音节抖), 200/300 是
 * "上升慢、下降更慢"(更迟钝)。改为标准 VU/PPM 表的**上升快、下降慢**:
 * 上升 80ms 消掉起跳迟钝感, 下降保持 200ms 回落依旧平滑不抖。
 * 上下时间常数分开保留, 便于以后再单独调。 */
#define LOUD_TAU_UP_MS          80U      /* 上升(起跳)时间常数 */
#define LOUD_TAU_DN_MS          200U     /* 下降(回落)时间常数 */

/* 自适应底噪跟踪器状态 */
typedef struct {
    uint32_t floor;                     /* 当前底噪估计(已含 B_min 补偿) */
    uint32_t peak_env;                  /* 噪声峰值包络(2s 窗内子窗最大值均值, 见 LOUD_PEAK_ENV_*) */
    uint32_t win_start_ms;              /* 当前子窗起点 */
    uint16_t win_min;                   /* 当前子窗内的最小值 */
    uint16_t win_max;                   /* 当前子窗内的最大值 */
    uint16_t ring_min[LOUD_FLOOR_WINS]; /* 各子窗最小值(环形) */
    uint16_t ring_max[LOUD_FLOOR_WINS]; /* 各子窗最大值(环形) */
    uint8_t  idx;                       /* 环形写指针 */
    uint8_t  count;                     /* 已填充子窗数 */
    uint8_t  steady_cnt;                /* 连续"平稳且高于底噪"子窗计数(环境突变兜底) */
    bool     inited;
} noise_tracker_t;

static noise_tracker_t s_loud_floor;    /* 响度模式底噪跟踪器 */

static void noise_tracker_init(noise_tracker_t *t, uint32_t now_ms)
{
    t->floor = LOUD_FLOOR_INIT;
    t->peak_env = (uint32_t)LOUD_FLOOR_INIT;   /* 初值同底噪, 2s 内被实测取代 */
    t->win_start_ms = now_ms;
    t->win_min = 0xFFFFU;
    t->win_max = 0U;
    for (uint8_t i = 0U; i < LOUD_FLOOR_WINS; i++) {
        t->ring_min[i] = 0xFFFFU;
        t->ring_max[i] = 0U;
    }
    t->idx = 0U;
    t->count = 0U;
    t->steady_cnt = 0U;
    t->inited = true;
}

/* 每帧调用: med 为中值滤波后的本帧信号, 返回当前底噪估计。
 * gate_open 为上一帧的噪声门状态(用于决定峰值包络是否允许学习) */
static uint32_t noise_floor_track(noise_tracker_t *t, uint16_t med, uint32_t now_ms,
                                 bool gate_open)
{
    if (!t->inited) {
        noise_tracker_init(t, now_ms);
    }
    if (med < LOUD_FLOOR_DROP_MIN) {
        return t->floor;                /* 采集掉帧/静音异常: 不参与统计(否则底噪塌底) */
    }
    if (med < t->win_min) { t->win_min = med; }
    if (med > t->win_max) { t->win_max = med; }

    uint32_t elapsed = now_ms - t->win_start_ms;
    if (elapsed < LOUD_FLOOR_WIN_MS) {
        return t->floor;                /* 子窗未结束 */
    }
    if (elapsed > 2000UL) {
        elapsed = 2000UL;               /* 异常长间隔保护 */
    }

    /* 子窗结束: 推入环形队列, 开启下一个子窗 */
    uint16_t sub_min = t->win_min;      /* 本子窗的最小值/最大值(用于上升门控) */
    uint16_t sub_max = t->win_max;
    /* 子窗内没有任何有效帧(整窗 med 都 < DROP_MIN, 麦克风掉帧/静音异常): 不推入队列,
     * 否则 win_min 仍是初值 0xFFFF 会把 mean_min 顶到上限(底噪被假抬)、win_max 仍是 0
     * 会把 mean_max 拉塌(噪声峰值包络被假降 -> 门限变低)。只重置子窗起点重新统计。 */
    if (sub_min == 0xFFFFU) {
        t->win_start_ms = now_ms;
        return t->floor;
    }
    t->ring_min[t->idx] = t->win_min;
    t->ring_max[t->idx] = t->win_max;
    t->idx = (uint8_t)((t->idx + 1U) % LOUD_FLOOR_WINS);
    if (t->count < LOUD_FLOOR_WINS) {
        t->count++;
    }
    t->win_min = 0xFFFFU;
    t->win_max = 0U;
    t->win_start_ms = now_ms;

    /* 2s 窗内的最小值 / 平均最小值 / 平均最大值 */
    uint32_t m = 0xFFFFUL;
    uint32_t sum = 0UL;
    uint32_t sum_max = 0UL;
    for (uint8_t i = 0U; i < t->count; i++) {
        if ((uint32_t)t->ring_min[i] < m) { m = t->ring_min[i]; }
        sum += (uint32_t)t->ring_min[i];
        sum_max += (uint32_t)t->ring_max[i];
    }
    uint32_t mean_min = sum / (uint32_t)t->count;
    uint32_t mean_max = sum_max / (uint32_t)t->count;
    /* 底噪估计: 各子窗最小值的均值 x B_min 补偿(比单取最小值更稳, 不受
     * 某一个极静子窗拉低底噪的影响) */
    uint32_t est = (mean_min * LOUD_FLOOR_BIAS_PCT) / 100U;
    if (est < LOUD_FLOOR_MIN) { est = LOUD_FLOOR_MIN; }
    if (est > LOUD_FLOOR_MAX) { est = LOUD_FLOOR_MAX; }

    int32_t dt = (int32_t)elapsed;

    /* 噪声峰值包络(见 LOUD_PEAK_ENV_* 注释): 门限要挡住噪声的"峰值"而不只是
     * "最安静瞬间"。只在"2s 窗看起来像环境噪声"(窗峰值均值 <= 底噪 x AMB_PCT,
     * 当前 2.5)时学习: 音乐期间窗内含响亮子窗, 均值远高于底噪 -> 整体冻结,
     * 包络不会被音乐峰值顶高(否则中等音量切小声人声时门限要等包络回落才起柱)。
     * 上升 0.5s(环境变吵立刻跟上); 下降 2s 且仅在噪声门关闭时允许
     * (门开着说明有信号, 音乐间隙不能让包络回落造成门限抖动)。 */
    {
        bool ambient = (mean_max <= (t->floor * LOUD_PEAK_ENV_AMB_PCT) / 100U);
        if (ambient) {
            uint32_t env_cap = (t->floor * LOUD_PEAK_ENV_MAX_PCT) / 100U;
            uint32_t env_target = (mean_max > env_cap) ? env_cap : mean_max;
            if (env_target > t->peak_env) {
                int32_t diff = (int32_t)env_target - (int32_t)t->peak_env;
                int32_t step = (diff * dt) / ((int32_t)LOUD_PEAK_ENV_RISE_TAU_MS + dt);
                if (step < 1) { step = 1; }
                t->peak_env = (uint32_t)((int32_t)t->peak_env + step);
            } else if ((env_target < t->peak_env) && (!gate_open)) {
                int32_t diff = (int32_t)t->peak_env - (int32_t)env_target;
                int32_t step = (diff * dt) / ((int32_t)LOUD_PEAK_ENV_FALL_TAU_MS + dt);
                if (step < 1) { step = 1; }
                t->peak_env = (uint32_t)((int32_t)t->peak_env - step);
            }
        }
    }

    if (est < t->floor) {
        /* 底噪下降: 快(环境变安静要立刻跟上) */
        int32_t diff = (int32_t)t->floor - (int32_t)est;
        int32_t step = (diff * dt) / ((int32_t)LOUD_FLOOR_FALL_TAU_MS + dt);
        if (step < 1) { step = 1; }
        t->floor = (uint32_t)((int32_t)t->floor - step);
    } else if (est > t->floor) {
        /* 底噪上升: 极慢, 且仅在"无明显信号"时才允许(否则音乐会抬高底噪)。
         * 判据 1: 各子窗最小值的均值 > 最小值 x1.5 -> 起伏大, 判为有信号(MCRA 思路);
         * 判据 2: 当前帧 > 估计值 x1.5 -> 正在发声, 不据此刻抬高底噪;
         * 判据 3(v4.24.0 补强): 本子窗最小值必须接近当前底噪(<= x1.5)——
         *        音乐中子窗最小值远高于底噪, 直接冻结, 堵住判据 1/2 的漏网;
         * 兜底: 环境突变(开风扇/开窗)时子窗最小值会持续高于底噪, 若连续
         *        LOUD_FLOOR_STEADY_WINS 个子窗都平稳(起伏 <=1.10, 稳态噪声特征),
         *        视为新环境底噪, 允许上抬。 */
        bool dynamic = (mean_min > m + (m >> LOUD_FLOOR_DYN_SHIFT)) ||
                       ((uint32_t)med > est + (est >> 1));
        bool near_floor = ((uint32_t)sub_min <=
                            (t->floor * LOUD_FLOOR_NEAR_PCT) / 100U);
        bool steady = ((uint32_t)sub_max <=
                       ((uint32_t)sub_min * LOUD_FLOOR_STEADY_PCT) / 100U);
        if (steady && !near_floor) {
            if (t->steady_cnt < 255U) { t->steady_cnt++; }
        } else {
            t->steady_cnt = 0U;
        }
        bool allow = near_floor
                   ? !dynamic
                   : (steady && (t->steady_cnt >= LOUD_FLOOR_STEADY_WINS));
        if (allow) {
            /* 上升目标: 接近底噪时用本子窗最小值封顶——音乐间隙的子窗最小值虽
             * 接近环境底噪, 但 2s 窗均值被响亮子窗污染(顶到上限 8000), 直接用
             * 它做目标会让每次漏网都抬 38。封顶后间隙最多把底噪抬到"本子窗
             * 最小值 x B_min"(约等于真实环境底噪), 音乐停 2s 内自然回落。 */
            uint32_t target = est;
            if (near_floor) {
                uint32_t cap = ((uint32_t)sub_min * LOUD_FLOOR_BIAS_PCT) / 100U;
                if (cap < target) { target = cap; }
            }
            if (target > t->floor) {
                int32_t diff = (int32_t)target - (int32_t)t->floor;
                int32_t step = (diff * dt) / ((int32_t)LOUD_FLOOR_RISE_TAU_MS + dt);
                t->floor = (uint32_t)((int32_t)t->floor + step);
            }
        }
    }
    return t->floor;
}

/* 一根柱的全部运行状态(响度单柱 + 频谱2 六根分频段柱共用) */
typedef struct {
    uint16_t prev1, prev2;      /* 中值滤波前 1/2 帧 */
    uint32_t last_ms;           /* 上次更新时刻(dt 积分, 与帧率无关) */
    uint8_t  level;             /* 0..255 包络后电平 */
    uint32_t scale;             /* 独立自适应量程峰值 */
    int32_t  peak_q8;           /* 峰值环高度 Q8 圈 (0..ROWS*256) */
    int32_t  vel_q8;            /* 峰值环下落速度 Q8 圈/秒 */
    uint32_t peak_hold_ms;      /* 峰值环保持计时 */
    bool     gate_open;         /* 噪声门状态 */
    uint32_t gate_hold_ms;      /* 噪声门关闭延时计时 */
    uint32_t gate_open_ms;      /* 噪声门开门持续计时 */
    bool     primed;            /* 中值滤波历史是否已填充(避免复位后的 0 值污染) */
    uint32_t win_lo;            /* 映射窗口下限(近期最小值), 仅响度模式用; 见 LOUD_WIN_* */
} bar_ch_t;

static bar_ch_t s_loud_ch;            /* 响度模式: 单柱(全环宽) */
static bar_ch_t s_col_ch[BANDS];      /* 频谱2: 6 根分频段柱 */

static void bar_ch_init(bar_ch_t *ch)
{
    ch->prev1 = 0U;
    ch->prev2 = 0U;
    ch->last_ms = 0U;
    ch->level = 0U;
    ch->scale = BAR_ADP_PEAK_MIN;
    ch->peak_q8 = 0;
    ch->vel_q8 = 0;
    ch->peak_hold_ms = 0U;
    ch->gate_open = false;
    ch->gate_hold_ms = 0U;
    ch->gate_open_ms = 0U;
    ch->primed = false;
    ch->win_lo = 0U;
}

/* 公共初始化(切换到任一音频模式时调用): 响度单柱 + 频谱2 六根柱全部复位,
 * 避免沿用上一模式的历史/电平/量程。底噪跟踪器刻意不复位——已学到的环境
 * 底噪跨模式保留, 切回响度模式时不必重新收敛 */
void app_spectrum_bar_init(void)
{
    bar_ch_init(&s_loud_ch);
    for (uint8_t b = 0U; b < BANDS; b++) {
        bar_ch_init(&s_col_ch[b]);
    }
}

/* 单柱电平映射(自适应量程): [峰值/4, 峰值] 铺到 0..ADP_HEADROOM,
 * 低于最近峰值 1/4 的视为背景熄灭(频谱1 为 1/3, 经典观感);
 * 低端迟滞在调用处按当前柱体状态处理(bar_log_level 只输出原始映射值) */
static uint8_t bar_log_level(uint32_t sig, uint32_t lo_q8, uint32_t hi_q8,
                             uint32_t min_span_q8)
{
    if (sig < BAR_LOG_FLOOR) {
        return 0U;
    }
    uint32_t q8 = log2_q8(sig);
    if (q8 <= lo_q8) {
        return 0U;
    }
    if (hi_q8 < lo_q8 + min_span_q8) {
        hi_q8 = lo_q8 + min_span_q8;
    }
    uint32_t out = ((q8 - lo_q8) * (uint32_t)ADP_HEADROOM) / (hi_q8 - lo_q8);
    if (out > 255UL) {
        out = 255UL;
    }
    return (uint8_t)out;
}

/* 一根柱的完整信号链(v4.24.0 由旧频谱2 单柱算法泛化而来):
 * raw 为本帧信号(响度模式: 时域 RMS; 频谱2: 该列 FFT 频段值),
 * floor_fixed 为该柱的定值底噪基线, gain_pct 为底噪扣除后的增益(%);
 * trk 非 NULL 时改用自适应底噪(响度模式), 忽略 floor_fixed;
 * tau_up_ms / tau_dn_ms 为包络上升/下降时间常数(传同一个值即对称包络) */
static void bar_ch_update(bar_ch_t *ch, uint16_t raw, uint32_t floor_fixed,
                          noise_tracker_t *trk, uint16_t gain_pct, uint32_t now_ms,
                          uint32_t rel_floor, uint32_t min_span_q8,
                          uint32_t tau_up_ms, uint32_t tau_dn_ms)
{
    /* 帧间隔(ms): 所有时间常数按 dt 积分, 帧率波动时速度不变。
     * 首帧(last_ms 初值 0)按 1ms 计: 否则 dt 虚高到钳位上限 100ms, 会让噪声门
     * 在一个音频帧内就走完开门持续(绕过 LOUD_GATE_OPEN_MS=70 的滤波)并让包络跳 55% */
    int32_t dt;
    if (!ch->primed) {
        dt = 1;
    } else {
        dt = (int32_t)(now_ms - ch->last_ms);
        if (dt <= 0) {
            dt = 1;
        } else if (dt > 100) {
            dt = 100;
        }
    }
    ch->last_ms = now_ms;

    /* 1) 3 帧中值滤波去尖峰。复位后首帧用本帧值填满历史, 否则头两帧 med=0
     *    会被底噪跟踪器当成"窗内最小值"把底噪拉塌(v4.24.0 实测踩过这个坑) */
    uint16_t med;
    if (!ch->primed) {
        ch->prev1 = raw;
        ch->prev2 = raw;
        ch->primed = true;
        med = raw;
    } else {
        med = median3(ch->prev2, ch->prev1, raw);
        ch->prev2 = ch->prev1;
        ch->prev1 = raw;
    }

    /* 底噪基线: 自适应跟踪(响度) 或 定值(频谱2 各频段) */
    uint32_t floor = (trk != NULL) ? noise_floor_track(trk, med, now_ms, ch->gate_open)
                                   : floor_fixed;

    /* 噪声门阈值: 定值底噪用固定迟滞; 自适应底噪用"底噪 x 系数"(oxideav
     * adaptive_noise_gate 的 margin / WLED squelch 同口径):
     *   开门 = 底噪 x2.0(约 +6dB), 关门 = 底噪 x1.25。
     * 加法迟滞在环境起伏大时会被瞬时峰值顶开门, 而安静时自适应量程收得很窄
     * (映射下限仅峰值/4), 门一开柱体就被噪声点亮——v4.24.0 实测踩过这个坑。
     * v4.24.0 补强: 底噪是最小统计法估出的"最安静瞬间", 本房间噪声峰值比它高
     * 2 倍以上(实测底噪 2200 / 噪声峰值 4570), 底噪 x2.0 正好压在噪声峰值线上,
     * 关门门限 x1.25 又低于噪声典型值 -> 门被顶开后永远关不上。门限同时参考
     * 噪声峰值包络: 开门 >= 包络 x1.10, 关门 >= 包络 x1.05
     * (系数当前值见 LOUD_GATE_PEAK_OPEN_PCT / LOUD_GATE_PEAK_CLOSE_PCT,
     *  试参过程见 LOUD_PEAK_ENV_* 处的注释)。 */
    uint32_t open_th, close_th;
    if (trk != NULL) {
        open_th  = (floor * LOUD_GATE_OPEN_PCT) / 100U;
        close_th = (floor * LOUD_GATE_CLOSE_PCT) / 100U;
        uint32_t env_open  = (trk->peak_env * LOUD_GATE_PEAK_OPEN_PCT) / 100U;
        uint32_t env_close = (trk->peak_env * LOUD_GATE_PEAK_CLOSE_PCT) / 100U;
        if (env_open > open_th)   { open_th  = env_open; }
        if (env_close > close_th) { close_th = env_close; }
        /* 绝对下限兜底(见 LOUD_GATE_ABS_* 注释): 只在底噪/包络估计塌陷时接管,
         * 正常工作时自适应门限(实测开 5600~6800 / 关 3926~6087)已高于这两个值 */
        if (open_th  < LOUD_GATE_ABS_OPEN_MIN)  { open_th  = LOUD_GATE_ABS_OPEN_MIN; }
        if (close_th < LOUD_GATE_ABS_CLOSE_MIN) { close_th = LOUD_GATE_ABS_CLOSE_MIN; }
    } else {
        open_th  = floor + BAR_GATE_HYST;
        close_th = (floor > BAR_GATE_HYST) ? (floor - BAR_GATE_HYST) : 0U;
    }

    /* 2) 噪声门(双阈值 + 开门持续 + 关门延时): 防止底噪附近闪烁
     *    开: med > open_th 持续 open_ms; 关: med < close_th 持续 hold_ms
     *    open_ms 响度 70ms / 频谱2 15ms(见 LOUD_GATE_OPEN_MS 注释) */
    uint32_t hold_ms = (trk != NULL) ? LOUD_GATE_HOLD_MS : BAR_GATE_HOLD_MS;
    uint32_t open_ms = (trk != NULL) ? LOUD_GATE_OPEN_MS : BAR_GATE_OPEN_MS;
    if (!ch->gate_open) {
        if ((uint32_t)med > open_th) {
            ch->gate_open_ms += (uint32_t)dt;
            if (ch->gate_open_ms >= open_ms) {
                ch->gate_open = true;
                ch->gate_open_ms = 0U;
                ch->gate_hold_ms = 0U;
            }
        } else {
            ch->gate_open_ms = 0U;
        }
    } else if ((uint32_t)med < close_th) {
        ch->gate_hold_ms += (uint32_t)dt;
        if (ch->gate_hold_ms >= hold_ms) {
            ch->gate_open = false;
            ch->gate_hold_ms = 0U;
        }
    } else {
        ch->gate_hold_ms = 0U;
    }

    uint32_t sig = 0U;
    if (ch->gate_open) {
        sig = ((uint32_t)med > floor) ? ((uint32_t)med - floor) : 0U;
        if (sig < BAR_DEADZONE) {
            sig = 0U;
        }
        sig = (sig * (uint32_t)gain_pct) / 100U;   /* 底噪扣除后增益均衡 */
    }

    /* 独立自适应量程: 峰值随本柱信号伸缩, 大声时柱体能到顶, 安静时量程收窄。
     * 双速释放(见 BAR_FAST_REL_* 注释): 信号远低于峰值(sig < 峰值 x0.25, 已落在相对门限
     * 以下的背景区, 映射输出本来就是 0)时改用 800ms 快速释放, 让量程在音量骤降/长时间
     * 间隙后 1~2 秒内重新收拢; 其余情况仍是 3s 慢释放。响度单柱与频谱2 六根柱同口径。 */
    uint32_t rel_tau_ms = ADP_RELEASE_TAU_MS;
    {
        uint32_t r_pre = (ch->scale > 0U) ? (((uint32_t)sig * 256U) / ch->scale) : 0U;
        if (r_pre < BAR_FAST_REL_RATIO_Q8) {
            rel_tau_ms = BAR_FAST_RELEASE_TAU_MS;
        }
    }
    ch->scale = adp_peak_track(ch->scale, sig, dt, BAR_ADP_PEAK_MIN, rel_tau_ms);

    /* 映射窗口下限(见 LOUD_WIN_* 注释): 响度模式跟踪"近期最小值", 让窗口贴合当前音乐
     * 的真实动态范围; 频谱2 六根柱(trk == NULL)仍用固定的 峰值/rel_floor, 行为不变。 */
    uint32_t win_lo = ch->scale / rel_floor;
    if (trk != NULL) {
        /* 近期最小值: 下降快(300ms)、上升慢(2s) */
        int32_t wd = (int32_t)sig - (int32_t)ch->win_lo;
        int32_t wtau = (int32_t)((wd > 0) ? LOUD_WIN_RISE_TAU_MS : LOUD_WIN_FALL_TAU_MS);
        int32_t wstep = (wd * dt) / (wtau + dt);
        if ((wstep == 0) && (wd != 0)) {
            wstep = (wd > 0) ? 1 : -1;
        }
        int32_t wv = (int32_t)ch->win_lo + wstep;
        if (wv < 0) { wv = 0; }
        ch->win_lo = (uint32_t)wv;

        /* 钳位在 [峰值/4, 峰值x0.84]: 下限 = 基准口径(中低音量与优化前等价),
         * 上限 = 最小动态范围保证(窗口至少 1/4 个八度) */
        uint32_t lo_min = ch->scale / rel_floor;
        uint32_t lo_max = ((uint32_t)ch->scale * LOUD_WIN_LO_MAX_PCT) / 100U;
        if (lo_max < lo_min) { lo_max = lo_min; }
        win_lo = ch->win_lo;
        if (win_lo < lo_min) { win_lo = lo_min; }
        if (win_lo > lo_max) { win_lo = lo_max; }
    }

    uint32_t hi_q8 = log2_q8(ch->scale);
    uint32_t lo_q8 = log2_q8(win_lo);
    /* 响度模式的窗口跨度已由 lo_max 钳到 >= 1/4 个八度, min_span 传 0(传 512 会把 hi
     * 顶回去, 峰值反而只映射到半高); 频谱2 保持原来的 min_span_q8 */
    uint8_t raw_out = bar_log_level(sig, lo_q8, hi_q8, (trk != NULL) ? 0U : min_span_q8);

    /* 窗口收窄量 f(Q8, 0..256): 由窗口跨度直接算出, 跨度 2 个八度 -> 0, <= 1/4 个八度 -> 1 */
    uint32_t narrow_q8 = 0U;
    if (trk != NULL) {
        uint32_t span_q8 = (hi_q8 > lo_q8) ? (hi_q8 - lo_q8) : 0U;
        if (span_q8 < LOUD_MIN_SPAN_Q8) {
            uint32_t range = LOUD_MIN_SPAN_Q8 - LOUD_WIN_SPAN_MIN_Q8;
            uint32_t d = LOUD_MIN_SPAN_Q8 - span_q8;
            narrow_q8 = (d >= range) ? 256U : ((d * 256U) / range);
        }
    }

    /* 低端迟滞(v4.23.4): 未点亮需映射值 >70 才起柱, 已点亮回落到 <40 才熄灭 */
    uint16_t target;
    if (ch->level != 0U) {
        target = (raw_out < BAR_OUT_OFF) ? 0U : (uint16_t)raw_out;
    } else {
        target = (raw_out < BAR_OUT_ON) ? 0U : (uint16_t)raw_out;
    }

    /* 窗口收窄时把输出下限抬到 LOUD_WIN_FLOOR_LEVEL: 加在亮/灭迟滞之后, 只改高度分布不改判定;
     * f=0(中低音量)时输出 = norm*ADP_HEADROOM, 与优化前一致; 仅在噪声门打开时生效,
     * 静音后柱体照常落回底圈微亮。 */
    if ((narrow_q8 > 0U) && ch->gate_open) {
        uint32_t base = ((uint32_t)LOUD_WIN_FLOOR_LEVEL * narrow_q8) / 256U;
        uint32_t room = (uint32_t)ADP_HEADROOM - base;
        target = (uint16_t)(base + ((uint32_t)target * room) / (uint32_t)ADP_HEADROOM);
    }

    /* 3) 一阶包络(按 dt 的时间常数, 与帧率无关): 上升/下降可取不同时间常数 */
    {
        int32_t diff = (int32_t)target - (int32_t)ch->level;
        int32_t tau = (int32_t)((diff > 0) ? tau_up_ms : tau_dn_ms);
        int32_t step = (diff * dt) / (tau + dt);
        if ((step == 0) && (diff != 0)) {
            step = (diff > 0) ? 1 : -1;
        }
        int32_t lv = (int32_t)ch->level + step;
        if (lv < 0) { lv = 0; }
        if (lv > 255) { lv = 255; }
        ch->level = (uint8_t)lv;
    }

    /* 4) 峰值环: 柱顶顶起, 保持 250ms 后按重力自由落体, 落回柱顶即停 */
    int32_t h_q8 = (int32_t)ch->level * (int32_t)ROWS;
    if (h_q8 >= ch->peak_q8) {
        ch->peak_q8 = h_q8;
        ch->vel_q8 = 0;
        ch->peak_hold_ms = 0U;
    } else if (ch->peak_hold_ms < BAR_PEAK_HOLD_MS) {
        ch->peak_hold_ms += (uint32_t)dt;
    } else {
        ch->vel_q8 += (int32_t)((BAR_GRAVITY_Q8 * dt) / 1000);
        ch->peak_q8 -= (int32_t)((ch->vel_q8 * dt) / 1000);
        if (ch->peak_q8 <= h_q8) {
            ch->peak_q8 = h_q8;
            ch->vel_q8 = 0;
            ch->peak_hold_ms = 0U;
        }
    }
}

/* 算一根柱在第 r 圈的亮度档: 柱体渐变 + 顶圈亚级压暗 + 底圈基础亮灯 + 峰值环 */
static uint8_t bar_ring_level(const bar_ch_t *ch, uint8_t r)
{
    uint8_t lvl = 0U;
    int32_t h_q8 = (int32_t)ch->level * (int32_t)ROWS;
    int32_t r_base = (int32_t)r * 256;
    if (h_q8 > r_base) {
        /* 柱体亮度: 音量幅度 x 底部暗顶部亮渐变, 顶圈按亚级占比压暗 */
        uint32_t grad = BAR_GRAD_BOTTOM +
                        ((uint32_t)(BAR_GRAD_TOP - BAR_GRAD_BOTTOM) * r) /
                        (ROWS - 1U);
        uint32_t v = ((uint32_t)ch->level * grad) / 255U;
        int32_t room = h_q8 - r_base;
        if (room < 256) {
            v = (v * (uint32_t)room) / 256U;
        }
        lvl = (v > 255UL) ? 255U : (uint8_t)v;
    }
    /* 基础亮灯(v4.23.6): 柱体全灭时底圈保持微亮, 设备在线可见 */
    if ((r == 0U) && (lvl < BAR_IDLE_GLOW)) {
        lvl = BAR_IDLE_GLOW;
    }
    /* 峰值环(v4.23.7): 环所在圈满亮(同列色, 无白点) */
    if ((int32_t)r == (ch->peak_q8 >> 8) && ch->peak_q8 >= 64) {
        lvl = 255U;
    }
    return lvl;
}

/* ===================== 响度模式: 时域 RMS 单柱音量表 =====================
 * 分析(v4.24.0): 原频谱2 单柱只反映总响度——FFT 全频段平均的能量按
 * Parseval 定理等于时域波形能量, 直接对 PCM 帧算 RMS 即可, 免掉整个 FFT
 * (CPU 大头), 延迟更低, 且不受频段划分影响。渲染与原单柱完全一致:
 * 16 圈单柱底暗顶亮 + 峰值环 + 底圈基础亮灯; 彩色配色沿柱高取色(同旧频谱2)。
 * 底噪基线为在线自适应(最小统计法 + 非对称平滑 + 动态冻结), 环境变化自动跟随。 */
void app_spectrum_bar_update(uint16_t raw, ws2812_palette_t palette,
                             uint32_t now_ms, uint8_t brightness_pct)
{
    uint8_t di = tone_index(brightness_pct);
    bool colorful = ws2812_palette_is_colorful(palette);

    bar_ch_update(&s_loud_ch, raw, 0U, &s_loud_floor, 100U, now_ms,
                  LOUD_REL_FLOOR, LOUD_MIN_SPAN_Q8,
                  LOUD_TAU_UP_MS, LOUD_TAU_DN_MS);

    ws2812_clear();
    uint8_t base_r = 0U, base_g = 0U, base_b = 0U;
    if (!colorful) {
        ws2812_palette_rgb(palette, &base_r, &base_g, &base_b);
    }
    for (uint8_t r = 0U; r < ROWS; r++) {
        uint8_t cr = base_r, cg = base_g, cb = base_b;
        if (colorful) {
            ws2812_palette_color(palette, r, ROWS, 0U, &cr, &cg, &cb);
        }
        uint8_t lvl = bar_ring_level(&s_loud_ch, r);
        if (lvl == 0U) {
            continue;
        }
        for (uint8_t p = 0U; p < WS2812_PER_TURN; p++) {
            paint_pixel((uint16_t)((uint16_t)r * WS2812_PER_TURN + p),
                        lvl, di, cr, cg, cb);
        }
    }
}

/* ===================== 频谱2: 6 根分频段能量柱 =====================
 * v4.24.0 重构: 原本整柱只用一个总响度, 但一圈 6 颗天然是 6 根竖直母线,
 * 每根显示一个频段——每根柱独立套用原单柱全套算法(中值滤波/噪声门/
 * 独立自适应量程/对数映射/迟滞/包络/峰值环/基础亮灯), 只是:
 *   信号源 = 该频段 FFT 值(与频谱1/3 同源, s_noise_floor/s_band_gain
 *   逐频段减底噪/增益均衡);
 *   颜色 = 彩色配色按列取色(与频谱1 的列一致, 观感统一), 白光配色用色温;
 *   每圈只点本列 1 颗(pos=b)。
 * 6 根柱互不共享峰值——各自弹到自己频段的相对高度, 观感更活泼(与频谱1
 * 的共享峰值刻意区分: 瀑布保留频谱倾斜, 分列柱保留逐柱独立跳动)。 */
void app_spectrum_columns_update(const uint16_t *bands, uint16_t band_count,
                                 ws2812_palette_t palette,
                                 uint32_t now_ms, uint8_t brightness_pct)
{
    uint8_t di = tone_index(brightness_pct);
    bool colorful = ws2812_palette_is_colorful(palette);

    /* 1) 6 根柱各自跑完整信号链 */
    for (uint8_t b = 0U; b < BANDS; b++) {
        uint16_t raw = ((bands != NULL) && (b < band_count)) ? bands[b] : 0U;
        bar_ch_update(&s_col_ch[b], raw, (uint32_t)s_noise_floor[b], NULL,
                      s_band_gain[b], now_ms, BAR_REL_FLOOR, BAR_MIN_SPAN_Q8,
                      BAR_TAU_UP_MS, BAR_TAU_DN_MS);
    }

    /* 2) 渲染: 每根柱 1 列 x 16 圈 */
    ws2812_clear();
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
            uint8_t lvl = bar_ring_level(&s_col_ch[b], r);
            if (lvl == 0U) {
                continue;
            }
            paint_pixel((uint16_t)((uint16_t)r * WS2812_PER_TURN + b),
                        lvl, di, cr, cg, cb);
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
 *   亮度: 球在空中固定较亮(200+), 落地后随该频段能量变暗;
 *         落底保持约 20% 基础亮度不消失(v4.23.10); 电平->高度增益 140%,
 *         跳动幅度更大(v4.23.10)。
 *   颜色: 彩色配色按列(b)沿色环取色(与频谱1一致), 白光配色用色温。
 * 物理参数(16 圈): g=80 圈/s^2 -> 顶落到底约 0.63s; 恢复系数 0.45
 * -> 第一次弹起约 3 圈, 第二次约 0.6 圈。
 */
#define GRAV_G_Q8       20480L     /* g = 80 圈/s^2 (Q8) */
#define GRAV_BOUNCE_NUM 116U       /* 恢复系数 116/256 ≈ 0.45 */
#define GRAV_STOP_Q8    60L        /* 触底速度低于此值(≈0.23圈/s)即停 */
#define GRAV_TRAIL_TAU_MS 101U     /* 余晖衰减时间常数(ms): 与旧 34.3Hz 每帧 x0.75 等效, 按 dt 积分 */
/* v4.23.14: 电平->高度增益 200%(原 140%)——共享峰值量程下, 非主导频段
 * 电平普遍只有 60~120/255(比峰值低 0.5~0.8 个八度), 140% 时球只到
 * 33%~66% 高度; 提到 200% 后电平 90 -> 71%、127 -> 顶满, 多数频段的球
 * 能弹得更高, 弱频段仍偏低保留频谱倾斜。(只作用于频谱3 的高度换算,
 * 不影响频谱1 的瀑布亮度映射) */
#define GRAV_LEVEL_GAIN   200U      /* 百分比 */
#define GRAV_IDLE_GLOW    50U       /* 落底基础亮度: 球停在底部时该格保持约 20% 微亮, 不消失 */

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
        /* 电平->高度: 放大 200% 让跳动幅度更大(v4.23.14), 钳位在柱顶 */
        int32_t h_q8 = ((int32_t)s_level[b] * y_max * (int32_t)GRAV_LEVEL_GAIN) /
                       (255 * 100);
        if (h_q8 > y_max) {
            h_q8 = y_max;
        }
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

        /* 球亮度: 空中保持可见(>=200), 贴近底部后随能量变暗;
         * 落底保持基础亮度 GRAV_IDLE_GLOW, 球不会完全消失(v4.23.10) */
        uint8_t bri = s_level[b];
        if (y > 16) {
            if (bri < 200U) {
                bri = 200U;
            }
        } else if (bri < GRAV_IDLE_GLOW) {
            bri = GRAV_IDLE_GLOW;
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
            paint_pixel((uint16_t)((uint16_t)r * WS2812_PER_TURN + b),
                        lvl, di, cr, cg, cb);
        }
    }
}
