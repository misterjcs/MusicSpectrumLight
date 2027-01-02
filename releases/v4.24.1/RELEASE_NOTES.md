# 音乐频谱灯 v4.24.1 发布说明

- 仓库：<https://github.com/misterjcs/MusicSpectrumLight>
- 发布页：<https://github.com/misterjcs/MusicSpectrumLight/releases/tag/v4.24.1>（已发布 2027-01-02）
- 发布日期：2027-01-02
- 目标硬件：STM32F103C8T6（LQFP48, 64KB Flash / 20KB SRAM, 72MHz）
- 硬件标识：`C8-I2S2-TOUCH-SPI`
- 固件版本宏：`FW_VERSION = 4.24.1`（[`include/board_config.h`](https://github.com/misterjcs/MusicSpectrumLight/blob/main/include/board_config.h)）
- 许可：MIT License（Copyright (c) 2026 misterjcs，见仓库根 [`LICENSE`](https://github.com/misterjcs/MusicSpectrumLight/blob/main/LICENSE)）
- 文档说明：本说明及 [README](https://github.com/misterjcs/MusicSpectrumLight/blob/main/README.md) / [CHANGELOG](https://github.com/misterjcs/MusicSpectrumLight/blob/main/CHANGELOG.md) 由 AI 助手（WorkBuddy）依据源码与调试记录整理生成，经作者审核

## 归档文件

| 文件 | 说明 |
|---|---|
| [`music-spectrum-light_v4.24.1_c8t6.bin`](https://github.com/misterjcs/MusicSpectrumLight/releases/download/v4.24.1/music-spectrum-light_v4.24.1_c8t6.bin) | 可直接烧录的固件（烧录地址 0x08000000，19,668 B） |
| [`music-spectrum-light_v4.24.1_c8t6.elf`](https://github.com/misterjcs/MusicSpectrumLight/releases/download/v4.24.1/music-spectrum-light_v4.24.1_c8t6.elf) | 含符号的 ELF，用于调试/反查 RAM 变量 |
| [`source_v4.24.1.zip`](https://github.com/misterjcs/MusicSpectrumLight/releases/download/v4.24.1/source_v4.24.1.zip) | 源码快照（`include/ ld/ src/ docs/ platformio.ini README.md CHANGELOG.md LICENSE`） |
| [`SHA256SUMS.txt`](https://github.com/misterjcs/MusicSpectrumLight/releases/download/v4.24.1/SHA256SUMS.txt) | 固件/源码 SHA-256 校验值 |
| [`RELEASE_NOTES.md`](https://github.com/misterjcs/MusicSpectrumLight/releases/download/v4.24.1/RELEASE_NOTES.md) | 本说明 |

固件 SHA-256：
`04e6e4c6b83a66c1a56a40408d89baf8677c2724f57ff63712c1dc9ccbbdae96`

## 本版主要变化（相对 v4.24.0）

### 响度模式：走路声不再点亮柱体
- 现象：响度模式下走动会把柱体顶起来。
- 根因（用 41 s 走路 RMS 数据离线仿真定位，不是"开门时间太短"）：底噪估计在脚步间隙塌陷——最小统计法子窗最小值低至 602~1148，底噪 2854 → 2058，自适应开门门限 5708 → 4238，而原绝对下限 4000 落在 4238 之下形同虚设，脚步峰值 4000~8157 直接顶开。
- 修复：`LOUD_GATE_ABS_OPEN_MIN` 4000 → **5500**、`LOUD_GATE_ABS_CLOSE_MIN` 2500 → **3500**（正好卡在"安静 5708"与"塌陷 4238"之间，安静时下限不接管、行为不变）；`LOUD_GATE_OPEN_MS` 15 → **70 ms**（脚步单次连续超阈中位 25 ms，音乐为持续信号）。
- 过程中试过把门限系数 200/125 抬到 230/140，但小声音乐起柱明显变弱（峰值 6748~8518 贴着抬高后的门限 6688），已退回到原来的 **200/125**。
- 同一份 41 s 数据离线仿真：开门 6 次 / 门开 1272 帧 → **0 次 / 0 帧**。

### 频谱1 / 3 去抖：撤回共享峰值的双速释放
- 根因是 v4.24.0 给量程加的"双速释放"：频谱1/3 的 6 个频段**共享**一个量程峰值，`fmax` 在 峰值×0.25 附近波动时释放速度在 3 s / 800 ms 间反复切换 → 映射窗口 `[峰值/3, 峰值]` 整体抖 → 6 列同时闪。
- 修复：`band_levels_update()` 恒用 3 s 慢释放；双速（800 ms）只保留给各自独立量程的响度 / 频谱2。

### 频谱1 渲染节流（约 200 Hz → 18 Hz）
- 瀑布每 55 ms 才上移一行，原 200 Hz 内容帧里约 10/11 帧与上一帧画面完全相同，但旧实现每帧都清屏 + 重绘 96 颗 + 重启整帧 DMA（发送约 2.7 ms / 5 ms，且频繁用 `ws2812_is_busy()` 挡住渲染）。
- `app_spectrum_update()` 改为返回"本次是否产生新画面"（新瀑布行 / 配色或亮度档变化 / 切换后首帧），`render_frame()` 据此决定是否刷新；**显示的行序列与原先逐帧重发完全一致，观感不变**。200 Hz 内容帧仍照常推进包络与峰值积分。
- 频谱2 / 3 / 响度逐帧都在变化，保持 200 Hz。

### 工程走查修复
- **首帧 dt 虚高**：`band_levels_update()` / `bar_ch_update()` 首次调用时 `last_ms` 初值 0 使 dt 被钳到 100 ms，包络首帧跳 55~74%，响度噪声门一帧就走完开门持续 → 改为首帧按 1 ms 计。
- **断流补零限流耦合**：原先借 `s_last_refresh_ms` 限流，与频谱1 节流耦合后间隔内每个主循环迭代都会置脏 → 改用独立时刻 `s_last_stall_ms`。
- **`ST_FAULT` 清屏**：原来每轮主循环都 `memset` 像素缓存（约 1e5 次/s）→ 收进 500 ms 刷新分支。
- 删除死代码 `fft_q15_range_avg()`、`band_levels_update()` 里恒假的 `raw > 65535` 判断；抽出 `paint_pixel()` 统一频谱1/2/3/响度四条渲染路径；同步过期注释与文档。

## 功能范围（6 种模式）

双击循环：常亮 → 流动 → 响度（单柱音量表）→ 频谱1（瀑布）→ 频谱2（6 根分频段柱）→ 频谱3（重力球）→ 常亮。

- 单击：配色循环（暖白 / 中性白 / 冷白 / 彩虹 / 马卡龙 / 多巴胺）
- 长按：亮度 5 档（20/40/60/80/100%）
- 超长按：灯带总开关
- 参数（配色/模式/亮度/开关）写 Flash 双备份区，掉电保持

> 升级提示：无模式枚举变化，从 v4.24.0 直接升级无迁移问题。

## 二次创作来源

- 托柱 LED 套件：MakerWorld <https://makerworld.com.cn/zh/models/606315>（profileId-551479）
- 「沙丘」灯罩：MakerWorld <https://makerworld.com.cn/zh/models/1099397>（作者 JustPrintIt），第三方模型，遵循原页面许可

## 设计参考

- 自适应底噪 / 噪声门 / AGC 思路参考 [WebRTC AGC2](https://webrtc.googlesource.com/src/) NoiseFloorEstimator、Martin (2001) *Noise Power Spectral Density Estimation Based on Optimal Smoothing and Minimum Statistics*、MCRA、[FastLED](https://github.com/FastLED/FastLED) `fl::audio` NoiseFloorTracker、[WLED](https://github.com/wled/WLED) audioreactive 的 squelch / 动态限制器。
- 大音量窗口参考社区经典的"滑动 min/max 归一化"写法（`minLvlAvg` / `maxLvlAvg` 慢速跟随 + 最小动态范围保证）。
- 本工程为独立 C 语言实现（无浮点、全部定点）。

## 资源占用（v4.24.1）

- Flash：18,700 B（占 64KB 的 28.5%），程序区 0x08000000~0x0800F7FF，末 2 页留参数双备份（0x0800FC00 / 0x0800FE00）
- RAM：静态 9,888 B（48.3%）+ `.ramfunc` 688 B，主栈保留 1536 B
- 构建：PlatformIO + arm-none-eabi-gcc，0 error / 0 warning；ST-Link 烧录 Verify OK

## 验证情况

- 编译：0 error / 0 warning；Flash 18,700 B（28.5%），RAM 9,888 B（48.3%）。
- 烧录：ST-Link 烧录 `Verify OK`。
- 工程走查后的运行态读 RAM 实测（ST-Link halt + mdw，两次间隔 1.5 s）：
  - `s_state = 2 (RUN)`、`s_func = 5 (响度)`；
  - 安静环境：噪声门 `gate_open = 0`、柱体 `level = 0`、量程 `scale = 700`（下限）、自适应底噪约 2647、噪声峰值包络 3368 → 3347——无噪声误点亮、底噪跟得上、首帧 dt 修复后门不再被单帧顶开。
- 抗脚步参数基于 41 s 真实走路 RMS 数据的离线仿真：修复前开门 6 次 / 1272 帧，修复后 0 次 / 0 帧。
- 频谱1 节流后画面内容与上一版逐帧一致（只减少重复重发）；建议实灯确认六态切换与频谱1/3 观感。
- 完整开发与调参记录（含全部试参链与踩坑过程）见 [`CHANGELOG.md`](https://github.com/misterjcs/MusicSpectrumLight/blob/main/CHANGELOG.md)。
