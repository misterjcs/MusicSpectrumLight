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
/* 频谱2 单柱取全频段能量: bin 2..126 ≈ 69Hz~4.32kHz(v4.23.12 宽化, 原 4..100
 * ≈137Hz~3.43kHz 偏人声; v4.23.15 上沿对齐频谱1/3 的 band5 边界 4.32kHz)。
 * 音乐风格普适: 纯低音(电子舞曲)、纯高音(镲片/hi-hat)都能驱动单柱;
 * 峰值被多 bin 平均稀释的问题由自适应量程自动补偿 */
#define SPECTRUM2_BIN_LO    2U
#define SPECTRUM2_BIN_HI    126U
#define SPECTRUM2_PINK_PCT  115U

/* 频谱1(瀑布)/频谱2(单柱)/频谱3(重力球)共用麦克风采集/自检/故障流程 */
static bool is_spectrum(app_func_t f)
{
    return (f == APP_FUNC_SPECTRUM) || (f == APP_FUNC_SPECTRUM2) ||
           (f == APP_FUNC_SPECTRUM3);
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
    /* 旧固件保存的模式号若已不存在(如已删除的频谱4=5)统一回落常亮, 保证枚举合法 */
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

static void save_params(void)
{
    param_body_t body;
    body.func = (uint8_t)s_func;
    body.palette = (uint8_t)s_palette;
    body.brightness = s_brightness;
    body.lamp_off = s_lamp_off ? 1U : 0U;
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

    if (is_spectrum(func)) {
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
 *   双击   -> 模式五态循环 常亮 -> 流动 -> 频谱1(瀑布) -> 频谱2(单柱) -> 频谱3(重力球) -> 常亮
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
        save_params();
        break;
    case KEY_DOUBLE: {
        app_func_t next;
        if (s_func == APP_FUNC_SOLID) {
            next = APP_FUNC_FLOW;
        } else if (s_func == APP_FUNC_FLOW) {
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
        save_params();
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
        save_params();
        break;
    case KEY_XLONG:
        s_lamp_off = !s_lamp_off;
        s_render_dirty = true;
        ack_start(4U);
        LOG_I("APP", "lamp_off -> %u", (unsigned)s_lamp_off);
        save_params();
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
                app_spectrum_update(s_bands, CFG_FFT_BANDS, s_palette, now, s_brightness);
                s_render_dirty = false;
                updated = true;
            }
            break;
        case APP_FUNC_SPECTRUM2:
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
    if (updated || (!is_spectrum(s_func) && ((now - s_last_refresh_ms) >= period))) {
        uint8_t br = s_brightness;
        if (wdt_safe_mode_required() && (br > 40U)) {
            br = 40U;   /* 连续看门狗复位后限亮, 防止复位风暴 */
        }
        if (ws2812_refresh(br)) {
            s_last_refresh_ms = now;
        }
    }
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

    if (!is_spectrum(s_func) || s_lamp_off) {
        return;
    }

    fft_q15_compute(s_pcm, CFG_FFT_N, s_mag, CFG_FFT_N / 2U);
    if (s_func == APP_FUNC_SPECTRUM2) {
        /* 频谱2: 全频段(bin 2..126)整体能量作为单柱幅度, 留在 s_bands[0] 便于回读标定 */
        s_bands[0] = fft_q15_range_avg(s_mag, CFG_FFT_N / 2U,
                                       SPECTRUM2_BIN_LO, SPECTRUM2_BIN_HI,
                                       SPECTRUM2_PINK_PCT);
        memset(&s_bands[1], 0, sizeof(s_bands) - sizeof(s_bands[0]));
    } else {
        fft_q15_to_bands(s_mag, CFG_FFT_N / 2U, s_bands, CFG_FFT_BANDS);
    }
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
    } else if (is_spectrum(s_func)) {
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
        if (is_spectrum(s_func) && ((now - s_last_audio_ms) > 200U)) {
            /* 音频流中断: 按刷新周期(200Hz)喂入全 0 频段并置 dirty,
             * 由 render_frame 统一渲染+刷新, 让柱高/峰值/球自然回落 */
            if ((now - s_last_refresh_ms) >= WS2812_REFRESH_MS) {
                memset(s_bands, 0, sizeof(s_bands));
                s_render_dirty = true;
            }
        }
        if (is_spectrum(s_func) && !inmp441_is_alive()) {
            s_fault_code = ERR_MIC_TIMEOUT;
            s_state = ST_FAULT;
            s_st_tick = now;
            LOG_E("APP", "mic stream lost, entering FAULT");
        } else {
            render_frame(now);
        }
        break;

    case ST_FAULT:
        ws2812_clear();
        if (!ws2812_is_busy() && (now - s_last_refresh_ms) >= 500U) {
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
