/* app_main.c — 业务状态机 (INIT/SELF_TEST/RUN/FAULT/SAFE)、按键与参数联动
 * 音频链路: INMP441 -> SPI2 模拟 I2S DMA -> 256点Q15 FFT -> 6频段 -> 灯带渲染
 */
#include <string.h>
#include "board_config.h"
#include "bsp_clock.h"
#include "bsp_gpio.h"
#include "bsp_i2s.h"
#include "bsp_ws2812.h"
#include "log.h"
#include "key.h"
#include "param.h"
#include "wdt.h"
#include "fft_q15.h"
#include "inmp441.h"
#include "ws2812.h"
#include "app_spectrum.h"
#include "app_light.h"
#include "app_main.h"

typedef enum {
    ST_INIT = 0,
    ST_SELF_TEST,
    ST_RUN,
    ST_FAULT,
    ST_SAFE
} app_state_t;

#define ERR_MIC_TIMEOUT  1U
/* 响度模式: 时域 RMS 直采总响度(免 FFT)。RMS 单位与 FFT 幅度平均不同,
 * 增益占位 100%, 烧录后读 RAM 实测安静/音乐 RMS 再标定(v4.24.0) */
#define LOUDNESS_GAIN_PCT  100U

/* 频谱1(瀑布)/频谱2(分列柱)/频谱3(重力球)/响度(单柱)共用麦克风采集/自检/故障流程 */
static bool is_audio_mode(app_func_t f)
{
    return (f == APP_FUNC_LOUDNESS) || (f == APP_FUNC_SPECTRUM) ||
           (f == APP_FUNC_SPECTRUM2) || (f == APP_FUNC_SPECTRUM3);
}

static app_state_t s_state = ST_INIT;
static app_func_t  s_func  = APP_FUNC_SOLID;
static ws2812_palette_t s_palette = PALETTE_RAINBOW;
static uint8_t     s_brightness = CFG_DEFAULT_BRIGHT;
static bool        s_lamp_off = false;
static uint8_t     s_fault_code = 0U;
static uint8_t     s_retry_cnt = 0U;
static uint32_t    s_st_tick = 0U;
static uint32_t    s_last_refresh_ms = 0U;
static uint32_t    s_last_audio_ms = 0U;
static uint32_t    s_last_fft_ms = 0U;
static uint32_t    s_last_render_ms = 0U;
static uint32_t    s_last_heartbeat_ms = 0U;
static uint32_t    s_last_stall_ms = 0U;   /* 断流补零限流时刻(独立于 s_last_refresh_ms) */
static bool        s_render_dirty = true;

/* 事件板载灯应答: 单击1闪 / 双击2闪 / 长按3闪 / 超长按4闪
 * 便于无串口时肉眼核对 MCU 实际收到的手势, 不影响 WS2812 灯带显示。 */
static uint8_t     s_ack_left = 0U;
static uint8_t     s_ack_on = 0U;
static uint32_t    s_ack_tick = 0U;

static void ack_start(uint8_t blinks)
{
    s_ack_left = blinks;
    s_ack_on = 1U;
    s_ack_tick = bsp_get_tick();
    bsp_status_led_on();
}

static void ack_poll(uint32_t now)
{
    if (s_ack_left == 0U) {
        return;
    }
    if ((now - s_ack_tick) < 100U) {
        return;
    }
    s_ack_tick = now;
    if (s_ack_on != 0U) {
        bsp_status_led_off();
        s_ack_on = 0U;
    } else {
        s_ack_left--;
        if (s_ack_left > 0U) {
            s_ack_on = 1U;
            bsp_status_led_on();
        }
    }
}

static int16_t  s_pcm[CFG_FFT_N];
static uint16_t s_mag[CFG_FFT_N / 2U];
static uint16_t s_bands[CFG_FFT_BANDS];

static void apply_params_from_flash(void)
{
    const param_body_t *p = param_get();
    /* 模式号越界统一回落常亮, 保证枚举合法。注意 v4.24.0 新增的 APP_FUNC_LOUDNESS 复用了
     * 早已删除的"频谱4=5"这个旧编号 —— 存有该旧值的设备升级后会直接进响度模式
     * (而不是回落常亮), 观感正常, 不需要特殊迁移 */
    s_func = (p->func < APP_FUNC_COUNT) ? (app_func_t)p->func : APP_FUNC_SOLID;
    s_palette = (p->palette < PALETTE_COUNT) ? (ws2812_palette_t)p->palette : PALETTE_RAINBOW;
    /* 亮度按档位对齐(旧参数可能是 51 步进遗留的 71 等值), 保证长按 5 档循环 */
    if ((p->brightness >= CFG_BRIGHT_MIN) && (p->brightness <= 100U)) {
        s_brightness = (uint8_t)((p->brightness / CFG_BRIGHT_STEP) * CFG_BRIGHT_STEP);
        if (s_brightness < CFG_BRIGHT_MIN) {
            s_brightness = CFG_BRIGHT_MIN;
        }
    } else {
        s_brightness = CFG_DEFAULT_BRIGHT;
    }
    s_lamp_off = (p->lamp_off != 0U);
    s_render_dirty = true;
}

/* 参数落盘: 内容未变则跳过, 并把连续多次手势合并成一次写入(v4.24.0)。
 * 原因: F103 擦一页 Flash 约 20ms, 期间 CPU 访问 Flash 被硬件 stall, SysTick 与
 * I2S DMA 中断全部被阻塞; 麦克风环形缓冲只有 512 样本(约 29ms), 一次擦除就会
 * 逼近溢出 -> 按键时音频卡顿/丢样。连续操作(连点配色、连切模式)若每次都擦,
 * 既卡顿又白白消耗 Flash 寿命(每页约 1 万次)。
 * 策略: 手势只标记 dirty, 距上次手势超过 CFG_PARAM_SAVE_DELAY_MS 才真正落盘;
 * 连续操作合并为 1 次写入, 单次操作也只是延后 1.5s(期间断电丢失的只是本次改动,
 * 灯光设备可接受)。内容与已落盘一致时直接跳过, 不擦 Flash。 */
#define CFG_PARAM_SAVE_DELAY_MS 1500U
static bool     s_param_dirty = false;
static uint32_t s_param_dirty_ms = 0U;

static void save_params_mark(void)
{
    s_param_dirty = true;
    s_param_dirty_ms = bsp_get_tick();
}

/* 主循环调用: 到点且内容确有变化才写 Flash */
static void save_params_poll(uint32_t now)
{
    if (!s_param_dirty || ((now - s_param_dirty_ms) < CFG_PARAM_SAVE_DELAY_MS)) {
        return;
    }
    s_param_dirty = false;

    param_body_t body;
    body.func = (uint8_t)s_func;
    body.palette = (uint8_t)s_palette;
    body.brightness = s_brightness;
    body.lamp_off = s_lamp_off ? 1U : 0U;

    const param_body_t *cur = param_get();
    if ((cur->func == body.func) && (cur->palette == body.palette) &&
        (cur->brightness == body.brightness) && (cur->lamp_off == body.lamp_off)) {
        return;   /* 内容与已落盘一致: 不擦 Flash */
    }
    if (!param_save(&body)) {
        LOG_W("APP", "param save failed, running with RAM state");
    }
}

/* 切换显示模式并同步状态机:
 *   频谱需要做麦克风自检(SELF_TEST), 失败走 FAULT->SAFE 重试流程;
 *   常亮/流动不依赖麦克风, 直接 RUN。
 * 切换时重置节流与重试计数, 若此前停在 FAULT/SAFE 则恢复正常运行态
 * (看门狗连续复位触发的 SAFE 限亮由 wdt_safe_mode_required 独立判定, 不受影响)。 */
static void app_switch_func(app_func_t func)
{
    s_func = func;
    s_render_dirty = true;
    s_last_render_ms = 0U;
    s_last_fft_ms = 0U;
    s_retry_cnt = 0U;
    s_last_audio_ms = bsp_get_tick();
    s_st_tick = bsp_get_tick();

    if (is_audio_mode(func)) {
        /* 无论是否安全模式都重置频谱运行态, 避免沿用上一模式的历史/电平 */
        app_spectrum_init();
        app_spectrum_bar_init();
        app_spectrum_grav_init();
        memset(s_bands, 0, sizeof(s_bands));
        if (wdt_safe_mode_required()) {
            s_state = ST_SAFE;
        } else {
            bsp_i2s_init();
            inmp441_init();
            s_state = ST_SELF_TEST;
        }
    } else if (wdt_safe_mode_required()) {
        s_state = ST_SAFE;
    } else {
        s_state = ST_RUN;
    }
}

/* 电容触摸手势映射:
 *   单击   -> 色彩模式循环
 *   双击   -> 模式六态循环 常亮 -> 流动 -> 响度(单柱 RMS) -> 频谱1(瀑布)
 *             -> 频谱2(6 根分频段柱) -> 频谱3(重力球) -> 常亮
 *   长按   -> 亮度 5 档循环(松开生效)
 *   超长按 -> 灯带总开关(熄灯/点亮) */
static void handle_key_event(key_event_t ev)
{
    if (ev == KEY_NONE) {
        return;
    }
    switch (ev) {
    case KEY_SHORT:
        s_palette = (ws2812_palette_t)(((uint8_t)s_palette + 1U) % PALETTE_COUNT);
        s_lamp_off = false;
        s_render_dirty = true;
        ack_start(1U);
        LOG_I("APP", "palette -> %u", (unsigned)s_palette);
        save_params_mark();
        break;
    case KEY_DOUBLE: {
        app_func_t next;
        if (s_func == APP_FUNC_SOLID) {
            next = APP_FUNC_FLOW;
        } else if (s_func == APP_FUNC_FLOW) {
            next = APP_FUNC_LOUDNESS;
        } else if (s_func == APP_FUNC_LOUDNESS) {
            next = APP_FUNC_SPECTRUM;
        } else if (s_func == APP_FUNC_SPECTRUM) {
            next = APP_FUNC_SPECTRUM2;
        } else if (s_func == APP_FUNC_SPECTRUM2) {
            next = APP_FUNC_SPECTRUM3;
        } else {
            next = APP_FUNC_SOLID;
        }
        app_switch_func(next);
        s_lamp_off = false;
        ack_start(2U);
        LOG_I("APP", "mode -> %u", (unsigned)s_func);
        save_params_mark();
        break;
    }
    case KEY_LONG:
        if (s_brightness >= 100U) {
            s_brightness = CFG_BRIGHT_MIN;
        } else {
            s_brightness = (uint8_t)(s_brightness + CFG_BRIGHT_STEP);
            if (s_brightness > 100U) {
                s_brightness = 100U;
            }
        }
        s_lamp_off = false;
        s_render_dirty = true;
        ack_start(3U);
        LOG_I("APP", "brightness -> %u%%", s_brightness);
        save_params_mark();
        break;
    case KEY_XLONG:
        s_lamp_off = !s_lamp_off;
        s_render_dirty = true;
        ack_start(4U);
        LOG_I("APP", "lamp_off -> %u", (unsigned)s_lamp_off);
        save_params_mark();
        break;
    default:
        break;
    }
}

static void render_frame(uint32_t now)
{
    bool updated = false;

    /* DMA 未发完时不消费 dirty: 新帧/新内容等下一轮再渲染并立即刷新, 不丢帧 */
    if (ws2812_is_busy()) {
        return;
    }

    if (s_lamp_off) {
        if (s_render_dirty) {
            ws2812_clear();
            s_render_dirty = false;
            updated = true;
        }
    } else {
        switch (s_func) {
        case APP_FUNC_SPECTRUM:
            if (s_render_dirty) {
                /* 频谱1 只有瀑布步进/配色或亮度档变化时才真正重绘, 由返回值决定是否刷新 */
                updated = app_spectrum_update(s_bands, CFG_FFT_BANDS,
                                              s_palette, now, s_brightness);
                s_render_dirty = false;
            }
            break;
        case APP_FUNC_SPECTRUM2:
            if (s_render_dirty) {
                app_spectrum_columns_update(s_bands, CFG_FFT_BANDS,
                                            s_palette, now, s_brightness);
                s_render_dirty = false;
                updated = true;
            }
            break;
        case APP_FUNC_LOUDNESS:
            if (s_render_dirty) {
                app_spectrum_bar_update(s_bands[0], s_palette, now, s_brightness);
                s_render_dirty = false;
                updated = true;
            }
            break;
        case APP_FUNC_SPECTRUM3:
            if (s_render_dirty) {
                app_spectrum_grav_update(s_bands, CFG_FFT_BANDS, s_palette, now, s_brightness);
                s_render_dirty = false;
                updated = true;
            }
            break;
        case APP_FUNC_SOLID:
            if (s_render_dirty || (now - s_last_render_ms) >= 500U) {
                app_light_solid(s_palette);
                s_last_render_ms = now;
                s_render_dirty = false;
                updated = true;
            }
            break;
        case APP_FUNC_FLOW:
            if ((now - s_last_render_ms) >= WS2812_REFRESH_MS) {
                app_light_flow(s_palette, now);
                s_last_render_ms = now;
                s_render_dirty = false;
                updated = true;
            }
            break;
        default:
            break;
        }
    }

    /* 动态画面(流动/频谱)按 WS2812_REFRESH_MS 刷新; 静态画面(常亮/熄灯)内容不变时只需
     * 500ms 心跳重发, 避免重复启动 DMA 在帧首引入瞬态毛刺 */
    uint32_t period = WS2812_REFRESH_MS;
    if (s_lamp_off || (s_func == APP_FUNC_SOLID)) {
        period = 500U;
    }
    /* 频谱模式只在有新内容时刷新(每个内容帧恰好显示一次, 不重发旧帧),
     * 其余模式保留周期心跳(常亮/熄灯 500ms, 流动按刷新周期) */
    if (updated || (!is_audio_mode(s_func) && ((now - s_last_refresh_ms) >= period))) {
        uint8_t br = s_brightness;
        if (wdt_safe_mode_required() && (br > 40U)) {
            br = 40U;   /* 连续看门狗复位后限亮, 防止复位风暴 */
        }
        if (ws2812_refresh(br)) {
            s_last_refresh_ms = now;
        }
    }
}

/* 整数平方根(逐位试商法, 无浮点): 响度模式 RMS 用, 输入 ≤ 2^31 */
static uint32_t isqrt32(uint32_t x)
{
    uint32_t res = 0U;
    uint32_t bit = 1UL << 30;
    while (bit > x) {
        bit >>= 2;
    }
    while (bit != 0U) {
        if (x >= (res + bit)) {
            x -= res + bit;
            res = (res >> 1) + bit;
        } else {
            res >>= 1;
        }
        bit >>= 2;
    }
    return res;
}

static void process_audio(uint32_t now)
{
    /* 无论节流与否均持续取走 DMA 数据, 避免 I2S 缓冲区溢出 */
    if (!inmp441_poll(s_pcm, CFG_FFT_N)) {
        return;
    }
    s_last_audio_ms = now;

    /* 滑窗 FFT 帧率 ≈200Hz(hop 44 样本), 此处仅防止 1ms 内重入 */
    if ((now - s_last_fft_ms) < CFG_FFT_MIN_INTERVAL_MS) {
        return;
    }
    s_last_fft_ms = now;

    if (!is_audio_mode(s_func) || s_lamp_off) {
        return;
    }

    if (s_func == APP_FUNC_LOUDNESS) {
        /* 响度模式: 时域 RMS 直接量总响度, 完全跳过 FFT。
         * Parseval 定理: 全频段频谱能量 = 时域能量, 单柱响度表不需要分频段;
         * Σ(x^2>>8) 对 256 点恰为 mean(x^2)(单次 >>8 截断误差可忽略),
         * 最大 256 * (32767^2>>8) ≈ 1.07e9 < 2^31 不溢出 */
        uint32_t acc = 0U;
        for (uint16_t i = 0U; i < CFG_FFT_N; i++) {
            int32_t x = s_pcm[i];
            acc += (uint32_t)((x * x) >> 8);
        }
        /* 钳位到 uint16_t: RMS 满幅约 32767, 增益一旦调到 200% 以上就会溢出截断
         * (回绕成小值 -> 柱体突然熄灭), 与 log2_q8(0) 同类隐患, 提前挡住 */
        uint32_t rms = ((uint32_t)isqrt32(acc) * LOUDNESS_GAIN_PCT) / 100U;
        s_bands[0] = (rms > 65535U) ? 65535U : (uint16_t)rms;
        memset(&s_bands[1], 0, sizeof(s_bands) - sizeof(s_bands[0]));
        s_render_dirty = true;
        return;
    }

    fft_q15_compute(s_pcm, CFG_FFT_N, s_mag, CFG_FFT_N / 2U);
    /* 频谱1/2/3 统一走 6 频段(v4.24.0: 频谱2 由全频段平均改为 6 根分频段柱,
     * 与频谱1/3 同源; 原全频段平均路径随响度模式改用时域 RMS 而移除) */
    fft_q15_to_bands(s_mag, CFG_FFT_N / 2U, s_bands, CFG_FFT_BANDS);
    /* 渲染与刷新交给 render_frame: 每个 FFT 帧恰好渲染并刷新一次, 帧间隔均匀 */
    s_render_dirty = true;
}

void app_init(void)
{
    s_state = ST_INIT;
    s_st_tick = bsp_get_tick();
    s_last_refresh_ms = 0U;
    s_last_audio_ms = s_st_tick;
    s_last_fft_ms = 0U;
    s_last_render_ms = 0U;
    s_last_stall_ms = s_st_tick;
    s_fault_code = 0U;
    s_retry_cnt = 0U;

    param_load();
    apply_params_from_flash();
    key_init();
    ws2812_init();
    /* 初始化 WS2812(SPI1+DMA1_Ch3) */
    (void)bsp_ws2812_init();
    app_spectrum_init();
    app_spectrum_bar_init();
    app_spectrum_grav_init();
    inmp441_init();
    bsp_i2s_init();
    fft_q15_ram_init();

    LOG_I("APP", "boot fw=%s hw=%s wdt_cause=%u reset_cnt=%lu",
          FW_VERSION_STR, HW_VERSION_STR, wdt_reset_cause(),
          (unsigned long)wdt_consecutive_iwdg_resets());

    if (wdt_safe_mode_required()) {
        s_state = ST_SAFE;
        s_st_tick = bsp_get_tick();
    } else if (is_audio_mode(s_func)) {
        s_state = ST_SELF_TEST;
        s_st_tick = bsp_get_tick();
    } else {
        /* 电容触摸版无频谱入口, 灯带显示不依赖 INMP441, 直接进入运行态 */
        s_state = ST_RUN;
        s_st_tick = bsp_get_tick();
    }
}

bool app_health_check(void)
{
    /* 麦克风断流由 app_poll 内的 SELF_TEST/FAULT/SAFE 状态机处理,
     * 不再因 I2S 异常停止喂狗(旧版直接停喂会触发 IWDG 复位风暴,
     * 且 Flash 恢复后仍停在频谱模式, 导致 3 次后进入整机限亮)。
     * 这里只在系统真正卡死(主循环不再喂狗)时由 IWDG 兜底。 */
    return true;
}

void app_poll(void)
{
    uint32_t now = bsp_get_tick();
    key_poll();
    handle_key_event(key_take_event());

    ack_poll(now);
    save_params_poll(now);   /* 延迟合并落盘: 距上次手势 1.5s 才写 Flash */
    if ((s_ack_left == 0U) &&
        ((now - s_last_heartbeat_ms) >= (s_state == ST_FAULT ? 150U : 500U))) {
        s_last_heartbeat_ms = now;
        bsp_status_led_toggle();
    }

    switch (s_state) {
    case ST_SELF_TEST:
        process_audio(now);
        if (inmp441_frame_count() >= 10U) {
            s_state = ST_RUN;
            s_retry_cnt = 0U;   /* 恢复成功清零: 不让历史失败占用后续重试预算(v4.23.12) */
            LOG_I("APP", "self test PASS, mic frames=%lu",
                  (unsigned long)inmp441_frame_count());
        } else if ((now - s_st_tick) > 800U) {
            s_fault_code = ERR_MIC_TIMEOUT;
            s_state = ST_FAULT;
            s_st_tick = now;
            LOG_E("APP", "INMP441 no data, err=%u", s_fault_code);
        }
        render_frame(now);
        break;

    case ST_RUN:
        process_audio(now);
        if (is_audio_mode(s_func) && ((now - s_last_audio_ms) > 200U)) {
            /* 音频流中断: 按刷新周期(200Hz)喂入全 0 频段并置 dirty,
             * 由 render_frame 统一渲染+刷新, 让柱高/峰值/球自然回落。
             * 节流必须用独立时刻: s_last_refresh_ms 在频谱1 节流后 55ms 才更新一次,
             * 若借它限流, 间隔内每个主循环迭代都会置 dirty -> 内容帧率暴涨,
             * dt 恒为 1ms 的包络/余晖会跑成实时速度的数倍 */
            if ((now - s_last_stall_ms) >= WS2812_REFRESH_MS) {
                s_last_stall_ms = now;
                memset(s_bands, 0, sizeof(s_bands));
                s_render_dirty = true;
            }
        }
        if (is_audio_mode(s_func) && !inmp441_is_alive()) {
            s_fault_code = ERR_MIC_TIMEOUT;
            s_state = ST_FAULT;
            s_st_tick = now;
            LOG_E("APP", "mic stream lost, entering FAULT");
        } else {
            render_frame(now);
        }
        break;

    case ST_FAULT:
        /* 清屏 + 每 500ms 重发一次低亮度黑帧(原先 ws2812_clear() 每轮主循环都 memset
         * 一遍像素缓存, 主循环约 1e5 次/s, 属无意义开销) */
        if (!ws2812_is_busy() && ((now - s_last_refresh_ms) >= 500U)) {
            ws2812_clear();
            ws2812_refresh(20U);
            s_last_refresh_ms = now;
        }
        if ((now - s_st_tick) > 3000U) {
            s_retry_cnt++;
            bsp_i2s_init();
            inmp441_init();   /* 重置滑窗/帧计数, 让重试自检重新真实计数 */
            s_last_audio_ms = bsp_get_tick();
            if (s_retry_cnt >= 3U) {
                s_state = ST_SAFE;
                LOG_E("APP", "retries exhausted -> SAFE mode");
            } else {
                s_state = ST_SELF_TEST;
                s_st_tick = bsp_get_tick();
                LOG_W("APP", "retry %u", s_retry_cnt);
            }
        }
        break;

    case ST_SAFE:
        /* 安全模式仅由 render_frame 限亮至 40%, 不锁死功能与配色,
         * 保证短按/长按在任何情况下都有效。 */
        process_audio(now);
        render_frame(now);
        break;

    case ST_INIT:
    default:
        s_state = ST_SELF_TEST;
        s_st_tick = now;
        break;
    }
}
