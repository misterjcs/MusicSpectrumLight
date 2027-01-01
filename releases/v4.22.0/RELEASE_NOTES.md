# 音乐频谱灯 v4.22.0 最终版发布说明

- 仓库：<https://github.com/misterjcs/MusicSpectrumLight>
- 发布页：<https://github.com/misterjcs/MusicSpectrumLight/releases/tag/v4.22.0>
- 发布日期：2027-01-01
- 目标硬件：STM32F103C8T6（LQFP48, 64KB Flash / 20KB SRAM, 72MHz）
- 硬件标识：`C8-I2S2-TOUCH-SPI`
- 固件版本宏：`FW_VERSION = 4.22.0`（[`include/board_config.h`](https://github.com/misterjcs/MusicSpectrumLight/blob/main/include/board_config.h)）
- 许可：MIT License（Copyright (c) 2026 misterjcs，见仓库根 [`LICENSE`](https://github.com/misterjcs/MusicSpectrumLight/blob/main/LICENSE)）
- 文档说明：本说明及 [README](https://github.com/misterjcs/MusicSpectrumLight/blob/main/README.md) / [CHANGELOG](https://github.com/misterjcs/MusicSpectrumLight/blob/main/CHANGELOG.md) 由 AI 助手（WorkBuddy）依据源码与调试记录整理生成，经作者审核

## 归档文件

| 文件 | 说明 |
|---|---|
| [`music-spectrum-light_v4.22.0_c8t6.bin`](https://github.com/misterjcs/MusicSpectrumLight/releases/download/v4.22.0/music-spectrum-light_v4.22.0_c8t6.bin) | 可直接烧录的固件（烧录地址 0x08000000，17932 B） |
| [`music-spectrum-light_v4.22.0_c8t6.elf`](https://github.com/misterjcs/MusicSpectrumLight/releases/download/v4.22.0/music-spectrum-light_v4.22.0_c8t6.elf) | 含符号的 ELF，用于调试/反查 RAM 变量 |
| [`source_v4.22.0.zip`](https://github.com/misterjcs/MusicSpectrumLight/releases/download/v4.22.0/source_v4.22.0.zip) | 源码快照（`include/ ld/ src/ docs/ platformio.ini README.md CHANGELOG.md LICENSE`） |
| [`SHA256SUMS.txt`](https://github.com/misterjcs/MusicSpectrumLight/releases/download/v4.22.0/SHA256SUMS.txt) | 固件 SHA-256 校验值 |
| [`RELEASE_NOTES.md`](https://github.com/misterjcs/MusicSpectrumLight/releases/download/v4.22.0/RELEASE_NOTES.md) | 本说明 |
| 仓库源码（在线浏览） | [`misterjcs/MusicSpectrumLight`](https://github.com/misterjcs/MusicSpectrumLight) · [`src/`](https://github.com/misterjcs/MusicSpectrumLight/tree/main/src) · [`include/`](https://github.com/misterjcs/MusicSpectrumLight/tree/main/include) · [`ld/`](https://github.com/misterjcs/MusicSpectrumLight/tree/main/ld) |

固件 SHA-256：
`3caa71098deb5e1ea7f1c4408a3cbacd6e078fa1542aa524f13093e5aa7cbe00`

## 功能范围（最终保留 5 种模式）

双击循环：常亮 → 流动 → 频谱1（瀑布）→ 频谱2（单柱 + 重力峰值）→ 频谱3（重力球）→ 常亮。

- 单击：配色循环（暖白 / 中性白 / 冷白 / 彩虹 / 马卡龙 / 多巴胺）
- 长按：亮度 5 档（20/40/60/80/100%）
- 超长按：灯带总开关
- Freqwave（原频谱4）及更早的 Ripple / GEQ 已全部移除；旧 Flash 中 `func=5` 自动回落常亮。

## 结构与外观

- 灯罩：MakerWorld「沙丘」台灯套装版（作者 JustPrintIt）<https://makerworld.com.cn/zh/models/1099397-sha-qiu-tai-deng-tao-zhuang-ban>，第三方模型，遵循原页面许可
- 接线底座：[`docs/3d/base_wiring_mount.3mf`](https://github.com/misterjcs/MusicSpectrumLight/blob/main/docs/3d/base_wiring_mount.3mf)（作者自绘，约 Ø70 mm × 高 18 mm）
- 实物照片：[`docs/images/01_dune_lamp_lit.jpg`](https://github.com/misterjcs/MusicSpectrumLight/blob/main/docs/images/01_dune_lamp_lit.jpg)、[`docs/images/02_led_column_bare.jpg`](https://github.com/misterjcs/MusicSpectrumLight/blob/main/docs/images/02_led_column_bare.jpg)
- 演示视频：[`docs/video/demo_dopamine_spectrum1.mp4`](https://github.com/misterjcs/MusicSpectrumLight/blob/main/docs/video/demo_dopamine_spectrum1.mp4)（18 s，多巴胺配色 · 频谱1 瀑布）、封面 [`docs/images/03_demo_video_poster.jpg`](https://github.com/misterjcs/MusicSpectrumLight/blob/main/docs/images/03_demo_video_poster.jpg)

## 版本记录（v4.17.0 以来）

| 版本 | 内容 |
|---|---|
| v4.17.0 | 新增频谱4（Ripple 低音涟漪） |
| v4.17.1 | Ripple 参数按成熟方案标定（WLED 风格） |
| v4.17.2 | 滑窗 FFT 提帧率（hop 64 → 约137Hz） |
| v4.18.0 | 性能根治：FFT 重写 + SRAM 执行 + -O2、WS2812 编码 uint32 拷贝、内容/刷新统一 200Hz |
| v4.19.0 | 移除 Ripple，换 GEQ |
| v4.20.0 | 移除 GEQ，换 Freqwave 波形环绕 |
| v4.21.0 | Freqwave 闪烁修复：包络改按 dt 积分 + 波形平滑 |
| **v4.22.0** | **移除 Freqwave（终版五态）；修复频谱3 余晖衰减回归、断流补 0 不刷新、FAULT 重试自检、安全模式切换未复位、频谱2 电平钳位** |

完整版本记录（v4.1.0 ~ v4.22.0）见 [`CHANGELOG.md`](https://github.com/misterjcs/MusicSpectrumLight/blob/main/CHANGELOG.md)。

## 资源占用（v4.22.0）

- Flash：16964 B（占 64KB 的 25.9%），程序区 0x08000000~0x0800F7FF，末 2 页留参数双备份（0x0800FC00 / 0x0800FE00）
- RAM：静态 9016 B + `.ramfunc` 688 B ≈ 9704 B，主栈保留 1536 B
- 编译：0 error / 0 warning（PlatformIO `env:bluepill_f103c8`，`-O2`）

## 烧录

```bash
git clone https://github.com/misterjcs/MusicSpectrumLight.git
cd MusicSpectrumLight
pio run -t upload                       # ST-Link SWD
```

或使用 ST-Link Utility / STM32CubeProgrammer 将 [`music-spectrum-light_v4.22.0_c8t6.bin`](https://github.com/misterjcs/MusicSpectrumLight/releases/download/v4.22.0/music-spectrum-light_v4.22.0_c8t6.bin) 写入 `0x08000000`。

硬件接线、BOM、复刻步骤与常见问题见 [`README.md`](https://github.com/misterjcs/MusicSpectrumLight/blob/main/README.md)。

## 重新编译

```bash
pio run
```
