# 音乐频谱灯 v4.24.0 发布说明

- 仓库：<https://github.com/misterjcs/MusicSpectrumLight>
- 发布页：<https://github.com/misterjcs/MusicSpectrumLight/releases/tag/v4.24.0>（待上传）
- 发布日期：2027-01-02
- 目标硬件：STM32F103C8T6（LQFP48, 64KB Flash / 20KB SRAM, 72MHz）
- 硬件标识：`C8-I2S2-TOUCH-SPI`
- 固件版本宏：`FW_VERSION = 4.24.0`（[`include/board_config.h`](https://github.com/misterjcs/MusicSpectrumLight/blob/main/include/board_config.h)）
- 许可：MIT License（Copyright (c) 2026 misterjcs，见仓库根 [`LICENSE`](https://github.com/misterjcs/MusicSpectrumLight/blob/main/LICENSE)）
- 文档说明：本说明及 [README](https://github.com/misterjcs/MusicSpectrumLight/blob/main/README.md) / [CHANGELOG](https://github.com/misterjcs/MusicSpectrumLight/blob/main/CHANGELOG.md) 由 AI 助手（WorkBuddy）依据源码与调试记录整理生成，经作者审核

## 归档文件

| 文件 | 说明 |
|---|---|
| [`music-spectrum-light_v4.24.0_c8t6.bin`](https://github.com/misterjcs/MusicSpectrumLight/releases/download/v4.24.0/music-spectrum-light_v4.24.0_c8t6.bin) | 可直接烧录的固件（烧录地址 0x08000000，19,668 B） |
| [`music-spectrum-light_v4.24.0_c8t6.elf`](https://github.com/misterjcs/MusicSpectrumLight/releases/download/v4.24.0/music-spectrum-light_v4.24.0_c8t6.elf) | 含符号的 ELF，用于调试/反查 RAM 变量 |
| [`source_v4.24.0.zip`](https://github.com/misterjcs/MusicSpectrumLight/releases/download/v4.24.0/source_v4.24.0.zip) | 源码快照（`include/ ld/ src/ docs/ platformio.ini README.md CHANGELOG.md LICENSE`） |
| [`SHA256SUMS.txt`](https://github.com/misterjcs/MusicSpectrumLight/releases/download/v4.24.0/SHA256SUMS.txt) | 固件/源码 SHA-256 校验值 |
| [`RELEASE_NOTES.md`](https://github.com/misterjcs/MusicSpectrumLight/releases/download/v4.24.0/RELEASE_NOTES.md) | 本说明 |

固件 SHA-256：
`c0fb2516d34153f39df9e3dd5c3bd3b158a74d98dbc5cffee0e3b24eceb831a7`

## 本版主要变化（相对 v4.23.16）

### 新增：响度模式（免 FFT 的时域音量表）
- 全频段 FFT 能量按 Parseval 定理等于时域波形能量，因此直接对 PCM 帧算整数 RMS 即可量总响度，**完全跳过 FFT**（CPU 大头），延迟更低且不受频段划分影响。
- 渲染与旧单柱一致：整圈 6 颗同亮显示一根 16 圈单柱 + 峰值环 + 底圈约 20% 基础亮灯。
- **在线自适应底噪**（参考 Martin 最小统计法 / WebRTC AGC2 NoiseFloorEstimator / MCRA / FastLED NoiseFloorTracker）：2 s 滑动最小 + 无偏补偿 + 下降快上升极慢 + 音乐期间冻结——开风扇 / 开窗 / 换房间都能自动跟随，不再依赖定值标定。
- **噪声峰值包络**：底噪估的是噪声"最安静瞬间"，而房间噪声峰值比它高 2 倍以上，门限只挂在最小值上会被噪声瞬态顶开（实测 30/30 帧门全开、无音乐时柱体常亮）。门限同时参考噪声峰值包络，并加绝对阈值兜底（仿 FastLED PR #2322：静音判断不能只依赖自适应估计）。
- **大音量优化**：滑动 min/max 归一化窗口（带最小动态范围保证），窗口收窄时输出下限抬到 4 圈——大音量 / 压缩音乐下窗口自动贴合真实动态范围，实测柱体行程从约 2.3 圈放大到 **6.3 圈**、0/24 帧落零。

### 重做：频谱2 由单柱改为 6 根分频段柱
- 一圈 6 颗天然是 6 根竖直母线，每根显示一个频段；6 根柱各自独立套用原单柱全套算法（通用 `bar_ch_update()`），信号源换成该频段的 FFT 值（与频谱1/3 同源）。
- 六根柱互不共享峰值，各自弹到自己频段的相对高度，观感更活泼。

### 响应速度：包络改快起慢落
- 定位：实测帧率 199.8 Hz、零溢出，采集链路正常；延迟预算里 RMS 窗 29 ms + 中值 5 ms + 开门持续 15 ms + 渲染 5 ms ≈ 54 ms，而**对称 200 ms 包络要 200 ms 才到 63%、460 ms 才到 90%**，占绝对主导。
- 改为标准 VU/PPM 表口径：**上升 80 ms / 下降 200 ms**。频谱2 与响度模式共用同一函数、此前参数完全相同，同步受益；频谱1/3 一直是 35/180 ms，所以从不迟钝。
- 频谱2 噪声门关门延时 200 → 600 ms：小声人声音节间隙只有 100~300 ms，200 ms 会让柱体随音节断续落零。

### 量程双速释放（四个音频模式共用）
- 信号低于峰值 ×0.25（已落在各模式相对门限之下、映射输出本来就是 0 的背景区）时，释放时间常数 3 s → 800 ms：音量骤降后 1~2 秒重新收拢，而不是暗上近 10 秒；其余情况仍是 3 s，既有观感不变。

### 按键落盘延迟合并
- F103 擦一页 Flash 约 20 ms，期间 CPU 被硬件 stall、音频中断全被阻塞，麦克风环形缓冲只有约 29 ms —— 一次擦除就逼近溢出。
- 手势只标记脏位、距上次手势 1.5 s 才落盘、内容未变则跳过：连点配色 / 连切模式现在只写 1 次。

### 全工程走查修复
- `log2_q8(0)` 死循环隐患（主循环卡死 → 看门狗复位 → 连续 3 次进 SAFE 限亮）；
- 响度 RMS 溢出截断（增益调高后回绕成小值 → 柱体突然熄灭）；
- 底噪子窗全掉帧污染统计（底噪假抬 / 噪声峰值包络假降）；
- 若干注释与代码不一致。

## 功能范围（6 种模式）

双击循环：常亮 → 流动 → **响度（单柱音量表）** → 频谱1（瀑布）→ **频谱2（6 根分频段柱）** → 频谱3（重力球）→ 常亮。

- 单击：配色循环（暖白 / 中性白 / 冷白 / 彩虹 / 马卡龙 / 多巴胺）
- 长按：亮度 5 档（20/40/60/80/100%）
- 超长按：灯带总开关
- 参数（配色/模式/亮度/开关）写 Flash 双备份区，掉电保持

> 升级提示：模式枚举新增 `APP_FUNC_LOUDNESS=5`，复用了早已删除的"频谱4=5"旧编号。存有该旧值的设备升级后会直接进入响度模式（而非回落常亮），观感正常，无需特殊迁移。

## 二次创作来源

- 托柱 LED 套件：MakerWorld <https://makerworld.com.cn/zh/models/606315>（profileId-551479）
- 「沙丘」灯罩：MakerWorld <https://makerworld.com.cn/zh/models/1099397>（作者 JustPrintIt），第三方模型，遵循原页面许可

## 设计参考

- 自适应底噪 / 噪声门 / AGC 思路参考 [WebRTC AGC2](https://webrtc.googlesource.com/src/) NoiseFloorEstimator、Martin (2001) *Noise Power Spectral Density Estimation Based on Optimal Smoothing and Minimum Statistics*、MCRA、[FastLED](https://github.com/FastLED/FastLED) `fl::audio` NoiseFloorTracker、[WLED](https://github.com/wled/WLED) audioreactive 的 squelch / 动态限制器。
- 大音量窗口参考社区经典的"滑动 min/max 归一化"写法（`minLvlAvg` / `maxLvlAvg` 慢速跟随 + 最小动态范围保证）。
- 本工程为独立 C 语言实现（无浮点、全部定点）。

## 资源占用（v4.24.0）

- Flash：18,700 B（占 64KB 的 28.5%），程序区 0x08000000~0x0800F7FF，末 2 页留参数双备份（0x0800FC00 / 0x0800FE00）
- RAM：静态 9,876 B（48.2%）+ `.ramfunc` 688 B，主栈保留 1536 B
- 构建：PlatformIO + arm-none-eabi-gcc，0 error / 0 warning；ST-Link 烧录 Verify OK

## 验证情况

- 响度模式读 RAM 实测（ST-Link halt + dump，帧率 199.8 Hz、零溢出）：
  - 安静环境 30/30 帧噪声门全关、柱体全灭（噪声点不亮）；
  - 小声音乐能顶开门（门限 6377，实测峰值 6748~10703）;
  - 大音量行程 6.3 圈、0/24 帧落零、底噪完全冻结不被音乐顶高;
  - 量程双速释放：一次峰值 12191 在约 2 秒内回落到 3530（改动前同幅度需约 10 秒）。
- 完整开发与调参记录（含全部试参链与踩坑过程）见 [`CHANGELOG.md`](https://github.com/misterjcs/MusicSpectrumLight/blob/main/CHANGELOG.md)。
