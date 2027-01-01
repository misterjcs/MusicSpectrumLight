# GitHub Release 记录 · v4.22.0

> 状态：**已发布**（2027-01-01）。
> - 仓库：<https://github.com/misterjcs/MusicSpectrumLight>
> - Release：<https://github.com/misterjcs/MusicSpectrumLight/releases/tag/v4.22.0>
> - tag：`v4.22.0`（指向本目录归档所在提交）；附件 5 个：bin / elf / source zip / SHA256SUMS / RELEASE_NOTES。
> 本文件为发布记录，正文与线上 Release 保持一致；后续版本请按同样格式新建。

## 发布参数

| 字段 | 值 |
|---|---|
| 仓库 | <https://github.com/misterjcs/MusicSpectrumLight>（public，默认分支 `main`） |
| Tag | `v4.22.0`（附注标签） |
| Target | `main` |
| Release title | `v4.22.0 — 音乐频谱灯终版（STM32F103C8T6）` |
| Release URL | <https://github.com/misterjcs/MusicSpectrumLight/releases/tag/v4.22.0> |
| 附件（Assets） | [`music-spectrum-light_v4.22.0_c8t6.bin`](https://github.com/misterjcs/MusicSpectrumLight/releases/download/v4.22.0/music-spectrum-light_v4.22.0_c8t6.bin)、[`music-spectrum-light_v4.22.0_c8t6.elf`](https://github.com/misterjcs/MusicSpectrumLight/releases/download/v4.22.0/music-spectrum-light_v4.22.0_c8t6.elf)、[`source_v4.22.0.zip`](https://github.com/misterjcs/MusicSpectrumLight/releases/download/v4.22.0/source_v4.22.0.zip)、[`SHA256SUMS.txt`](https://github.com/misterjcs/MusicSpectrumLight/releases/download/v4.22.0/SHA256SUMS.txt)、[`RELEASE_NOTES.md`](https://github.com/misterjcs/MusicSpectrumLight/releases/download/v4.22.0/RELEASE_NOTES.md) |
| 仓库 topics | `stm32` `stm32f103` `ws2812` `fft` `music-visualizer` `spectrum-analyzer` `inmp441` `platformio` `embedded` `c` `led` |

## Release 正文

### 音乐频谱灯 v4.22.0 · 终版

84 颗 WS2812 螺旋灯柱 + INMP441 数字麦克风的桌面音乐频谱灯，STM32F103C8T6 裸机固件。本版为定版发布：模式确定为五态，并修复了高帧率化之后旧模式出现的回归问题。

**亮点**

- 3 种频谱模式 + 2 种氛围模式：频谱1 瀑布、频谱2 单柱 + 重力峰值、频谱3 重力球、常亮、流动
- 6 种配色（3 档色温 + 彩虹 / 马卡龙 / 多巴胺）、5 档亮度、灯带总开关
- 单颗按键四手势（单击 / 双击 / 长按 / 超长按），**电容触摸模块（TTP223）或普通轻触按键均可**
- 实时音频链路：17,578 Hz 采样 → 8,789 Hz → 256 点定点 FFT → 6 对数频段，滑窗 hop 44，内容与显示同为 **200 Hz**
- 可靠性：IWDG 2 s、麦克风上电自检 / 断流恢复、Flash 参数 CRC32 双备份、分级串口日志

**五态模式循环（双击）**

常亮 → 流动 → 频谱1 瀑布 → 频谱2 单柱 → 频谱3 重力球 → 常亮

**本版变更**

- 移除频谱4（Freqwave）及更早的 Ripple / GEQ 方案，双击循环恢复五态；旧 Flash 中的 `func=5` 自动回落常亮
- 修复频谱3 余晖按帧衰减导致的拖尾消失，改为按 dt 指数衰减（τ = 101 ms，与帧率无关）
- 修复音频断流补 0 画面不刷新、FAULT 重试未重置麦克风状态、安全模式切频谱未复位状态、频谱2 电平无钳位
- 清理未使用函数与过时注释，0 error / 0 warning

**资源占用**

| 项目 | 占用 |
|---|---|
| Flash | 16,964 B（25.9 %，64 KB） |
| RAM | 9,016 B（44.0 %，20 KB）+ 688 B FFT 代码常驻 SRAM |

**烧录**

- 方式一：ST-Link 经 SWD 把本页附件 [`music-spectrum-light_v4.22.0_c8t6.bin`](https://github.com/misterjcs/MusicSpectrumLight/releases/download/v4.22.0/music-spectrum-light_v4.22.0_c8t6.bin) 烧录到 `0x08000000`（推荐）
- 方式二：`git clone https://github.com/misterjcs/MusicSpectrumLight.git` 后 `pio run -t upload`
- 固件 SHA-256：`3caa71098deb5e1ea7f1c4408a3cbacd6e078fa1542aa524f13093e5aa7cbe00`（见 [`SHA256SUMS.txt`](https://github.com/misterjcs/MusicSpectrumLight/releases/download/v4.22.0/SHA256SUMS.txt)）

**硬件要点**

- MCU：STM32F103C8T6；WS2812 × 84（6 颗/圈 × 14 圈）接 PA7（SPI1，经 2N7002 做 3.3 V→6 V 电平转换）
- 麦克风：INMP441 接 PB12(WS) / PB13(SCK) / PB15(SD)，**L/R 必须接 GND 或 VDD**
- 按键：PB0–GND，电容触摸模块或轻触按键均可；灯带 5 V 独立供电、与 MCU 共地（实物未接储能电容，可选加 470~1000 µF 改善全亮闪烁）

**实物与结构件**

- 实物照片：[`docs/images/`](https://github.com/misterjcs/MusicSpectrumLight/tree/main/docs/images)（[点灯效果](https://github.com/misterjcs/MusicSpectrumLight/blob/main/docs/images/01_dune_lamp_lit.jpg)、[裸灯柱与底座](https://github.com/misterjcs/MusicSpectrumLight/blob/main/docs/images/02_led_column_bare.jpg)）
- 演示视频：[`docs/video/demo_dopamine_spectrum1.mp4`](https://github.com/misterjcs/MusicSpectrumLight/blob/main/docs/video/demo_dopamine_spectrum1.mp4)（安装完成后，多巴胺配色 · 频谱1 瀑布，18 s / 720×1280 / 1.1 MB；封面 [`03_demo_video_poster.jpg`](https://github.com/misterjcs/MusicSpectrumLight/blob/main/docs/images/03_demo_video_poster.jpg)）
- 外壳 / 灯罩：3D 打印模型「沙丘」台灯套装版（MakerWorld，作者 JustPrintIt）—— <https://makerworld.com.cn/zh/models/1099397-sha-qiu-tai-deng-tao-zhuang-ban>（文件与许可以原页面为准，本仓库不分发）
- 接线底座打印件：[`docs/3d/base_wiring_mount.3mf`](https://github.com/misterjcs/MusicSpectrumLight/blob/main/docs/3d/base_wiring_mount.3mf)（作者自绘，约 Ø70 mm × 18 mm，MIT）

**文档**

- 完整介绍（项目概述 / 硬件 / 软件 / 复刻说明）：[`README.md`](https://github.com/misterjcs/MusicSpectrumLight/blob/main/README.md)
- 版本记录 v4.1.0 ~ v4.22.0：[`CHANGELOG.md`](https://github.com/misterjcs/MusicSpectrumLight/blob/main/CHANGELOG.md)
- 发布说明：[`RELEASE_NOTES.md`](https://github.com/misterjcs/MusicSpectrumLight/releases/download/v4.22.0/RELEASE_NOTES.md)
- 许可证：[`LICENSE`](https://github.com/misterjcs/MusicSpectrumLight/blob/main/LICENSE)（MIT，Copyright (c) 2026 misterjcs）；说明文档由 AI 助手（WorkBuddy）依据源码与开发记录整理生成、经作者审核

## 发布前检查清单

- [x] `LICENSE`（MIT，misterjcs）已生成，README 第 8 节已去掉“待确认”
- [x] README 已注明按键二选一（TTP223 或轻触按键）、实物未接储能电容
- [x] README 已注明文档由 AI 整理生成
- [x] Release 正文与附件清单已备好（本文件）
- [x] 实物照片 2 张已放入 `docs/images/` 并在 README 顶部展示
- [x] 接线底座 3mf 已放入 `docs/3d/base_wiring_mount.3mf`
- [x] 外壳来源（MakerWorld「沙丘」台灯套装版）已在 README 2.4 与本节注明链接与许可边界
- [x] 演示视频已放入 `docs/video/demo_dopamine_spectrum1.mp4` 并生成封面 `docs/images/03_demo_video_poster.jpg`
- [x] 仓库名与 GitHub ID 最终确认后推送（misterjcs/MusicSpectrumLight，2027-01-01 发布）
- [x] 材料内文件 / 章节引用已补全为可点击链接（README / CHANGELOG / RELEASE_NOTES 与线上 Release 正文同步）
