# GitHub Release 记录 · v4.24.1

> 状态：**已发布**（2027-01-02）。
> - 仓库：<https://github.com/misterjcs/MusicSpectrumLight>
> - Release：<https://github.com/misterjcs/MusicSpectrumLight/releases/tag/v4.24.1>
> - tag：`v4.24.1`（指向包含本目录归档的提交 `3260526`）；附件 5 个：bin / elf / source zip / SHA256SUMS / RELEASE_NOTES。
> 本文件为发布记录与文案底稿，发布时把下方「Release 正文」整段粘贴到 GitHub Release；发布后把状态改为「已发布」并补上日期。

## 发布参数

| 字段 | 值 |
|---|---|
| 仓库 | <https://github.com/misterjcs/MusicSpectrumLight>（public，默认分支 `main`） |
| Tag | `v4.24.1`（附注标签） |
| Target | `main` |
| Release title | `v4.24.1 — 音乐频谱灯（响度抗脚步 · 频谱去抖 · 工程梳理）` |
| Release URL | <https://github.com/misterjcs/MusicSpectrumLight/releases/tag/v4.24.1> |
| 附件（Assets） | [`music-spectrum-light_v4.24.1_c8t6.bin`](https://github.com/misterjcs/MusicSpectrumLight/releases/download/v4.24.1/music-spectrum-light_v4.24.1_c8t6.bin)、[`music-spectrum-light_v4.24.1_c8t6.elf`](https://github.com/misterjcs/MusicSpectrumLight/releases/download/v4.24.1/music-spectrum-light_v4.24.1_c8t6.elf)、[`source_v4.24.1.zip`](https://github.com/misterjcs/MusicSpectrumLight/releases/download/v4.24.1/source_v4.24.1.zip)、[`SHA256SUMS.txt`](https://github.com/misterjcs/MusicSpectrumLight/releases/download/v4.24.1/SHA256SUMS.txt)、[`RELEASE_NOTES.md`](https://github.com/misterjcs/MusicSpectrumLight/releases/download/v4.24.1/RELEASE_NOTES.md) |
| 仓库 topics | `stm32` `stm32f103` `ws2812` `fft` `music-visualizer` `spectrum-analyzer` `inmp441` `platformio` `embedded` `c` `led` |

## 待执行发布步骤

1. 本地已提交 `v4.24.1`（见 `git log`），确认工作区干净：`git status --short`。
2. 推送提交：`git push origin main`。
3. 打标签并推送：`git tag -a v4.24.1 -m "v4.24.1"` → `git push origin v4.24.1`。
4. 创建 Release（网页或 `gh`）：
   ```bash
   gh release create v4.24.1 \
     releases/v4.24.1/music-spectrum-light_v4.24.1_c8t6.bin \
     releases/v4.24.1/music-spectrum-light_v4.24.1_c8t6.elf \
     releases/v4.24.1/source_v4.24.1.zip \
     releases/v4.24.1/SHA256SUMS.txt \
     releases/v4.24.1/RELEASE_NOTES.md \
     --title "v4.24.1 — 音乐频谱灯（响度抗脚步 · 频谱去抖 · 工程梳理）" \
     --notes-file releases/v4.24.1/RELEASE_NOTES.md
   ```
   （网页发布则：新建 tag `v4.24.1` → 标题填上表 Release title → 正文粘贴下方「Release 正文」→ 上传 5 个附件。）
5. 发布后：把本文件状态改为「已发布（日期）」，并按 v4.22.0 的做法同步 README「GitHub Release」与 CHANGELOG 顶部链接到 v4.24.1 发布页。

## Release 正文

### 音乐频谱灯 v4.24.1 · 响度抗脚步 · 频谱去抖 · 工程梳理

96 颗 WS2812 螺旋灯柱 + INMP441 数字麦克风的桌面音乐频谱灯，STM32F103C8T6 裸机固件。本版在 v4.24.0（新增响度模式、频谱2 重做为 6 根分频段柱）基础上，修掉响度误触发、频谱1/3 抖动，并把频谱1 的刷新从 200 Hz 降到实际内容帧率。

**亮点**

- 6 种模式：常亮、流动、**响度（免 FFT 时域 RMS 音量表）**、频谱1 瀑布、频谱2 6 根分频段柱、频谱3 重力球
- 6 种配色（3 档色温 + 彩虹 / 马卡龙 / 多巴胺）、5 档亮度、灯带总开关
- 单颗按键四手势（单击 / 双击 / 长按 / 超长按），**电容触摸模块（TTP223）或普通轻触按键均可**
- 实时音频链路：17,578 Hz 采样 → 8,789 Hz → 256 点定点 FFT → 6 对数频段，滑窗 hop 44；响度模式直接时域 RMS、完全跳过 FFT
- 可靠性：IWDG 2 s、麦克风上电自检 / 断流恢复、Flash 参数 CRC32 双备份、按键落盘延迟合并、分级串口日志

**六态模式循环（双击）**

常亮 → 流动 → 响度 → 频谱1 瀑布 → 频谱2 六柱 → 频谱3 重力球 → 常亮

**本版变更（相对 v4.24.0）**

- **响度抗脚步**：走路声不再顶亮柱体。用 41 s 逐帧 RMS 离线仿真定位到底噪估计在脚步间隙塌陷（门限 5708 → 4238，原绝对下限 4000 形同虚设），把绝对下限提到 5500 / 3500、开门持续 15 → 70 ms；幅度门限系数退回 2.0 / 1.25，小声音乐起柱不变。同一份数据开门 6 次 → 0 次
- **频谱1 / 3 去抖**：撤回共享峰值的双速释放（`fmax` 在阈值附近波动会让释放速度在 3 s / 800 ms 间反复切，6 列整体闪），恒用 3 s 慢释放；双速只保留给各自独立量程的响度 / 频谱2
- **频谱1 渲染节流**：瀑布每 55 ms 才上移一行，只在真正产生新画面（新行 / 配色或亮度变化 / 首帧）时刷新，200 Hz → 约 18 Hz；画面内容不变，省掉约 10/11 的无意义整帧 DMA
- **工程走查**：修首帧 `dt` 虚高（包络首帧跳 55~74%、响度门一帧走完开门持续）、断流补零限流与刷新节流耦合、FAULT 清屏每轮 memset；删死代码 `fft_q15_range_avg()` 与恒假判断；抽出 `paint_pixel()` 统一四条渲染路径；同步过期注释与文档

**资源占用**

| 项目 | 占用 |
|---|---|
| Flash | 18,700 B（28.5 %，64 KB） |
| RAM | 9,888 B（48.3 %，20 KB）+ 688 B FFT 代码常驻 SRAM |

**烧录**

- 方式一：ST-Link 经 SWD 把本页附件 [`music-spectrum-light_v4.24.1_c8t6.bin`](https://github.com/misterjcs/MusicSpectrumLight/releases/download/v4.24.1/music-spectrum-light_v4.24.1_c8t6.bin) 烧录到 `0x08000000`（推荐）
- 方式二：`git clone https://github.com/misterjcs/MusicSpectrumLight.git` 后 `pio run -t upload`
- 固件 SHA-256：`04e6e4c6b83a66c1a56a40408d89baf8677c2724f57ff63712c1dc9ccbbdae96`（见 [`SHA256SUMS.txt`](https://github.com/misterjcs/MusicSpectrumLight/releases/download/v4.24.1/SHA256SUMS.txt)）

**硬件要点**

- MCU：STM32F103C8T6；WS2812 × 96（6 颗/圈 × 16 圈）接 PA7（SPI1 + DMA，经 2N7002 同相电平转换，实板 6 V 上拉）
- 麦克风：INMP441 接 PB12(WS) / PB13(SCK) / PB15(SD)，**L/R 必须接 GND 或 VDD**
- 按键：PB0–GND，电容触摸模块或轻触按键均可；灯带 5 V 独立供电、与 MCU 共地（实物未接储能电容，可选加 470~1000 µF 改善全亮闪烁）

**实物与结构件**

- 实物照片：[`docs/images/`](https://github.com/misterjcs/MusicSpectrumLight/tree/main/docs/images)
- 演示视频：[`docs/video/demo_dopamine_spectrum1.mp4`](https://github.com/misterjcs/MusicSpectrumLight/blob/main/docs/video/demo_dopamine_spectrum1.mp4)（多巴胺配色 · 频谱1 瀑布，18 s / 720×1280 / 1.1 MB）
- 外壳 / 灯罩：3D 打印模型「沙丘」台灯套装版（MakerWorld，作者 JustPrintIt）—— <https://makerworld.com.cn/zh/models/1099397-sha-qiu-tai-deng-tao-zhuang-ban>（文件与许可以原页面为准，本仓库不分发）
- 接线底座打印件：[`docs/3d/base_wiring_mount.3mf`](https://github.com/misterjcs/MusicSpectrumLight/blob/main/docs/3d/base_wiring_mount.3mf)（作者自绘，MIT）

**文档**

- 完整介绍（项目概述 / 硬件 / 软件 / 复刻说明）：[`README.md`](https://github.com/misterjcs/MusicSpectrumLight/blob/main/README.md)
- 版本记录 v4.1.0 ~ v4.24.1：[`CHANGELOG.md`](https://github.com/misterjcs/MusicSpectrumLight/blob/main/CHANGELOG.md)
- 发布说明：[`RELEASE_NOTES.md`](https://github.com/misterjcs/MusicSpectrumLight/releases/download/v4.24.1/RELEASE_NOTES.md)
- 许可证：[`LICENSE`](https://github.com/misterjcs/MusicSpectrumLight/blob/main/LICENSE)（MIT，Copyright (c) 2026 misterjcs）；说明文档由 AI 助手（WorkBuddy）依据源码与开发记录整理生成、经作者审核

## 发布前检查清单

- [x] 源码改动已复核、编译 0 error / 0 warning
- [x] ST-Link 烧录 `Verify OK`，OpenOCD 读 RAM 核对运行态（RUN / 响度 / 门关 / 底噪跟得上）
- [x] 版本号 `FW_VERSION = 4.24.1`，ELF 内版本字符串已确认
- [x] `releases/v4.24.1/` 已生成 bin / elf / source zip / SHA256SUMS / RELEASE_NOTES
- [x] `RELEASE_NOTES.md`、`GITHUB_RELEASE.md`（本文件）已写
- [x] README（版本号、指标、目录树、发布归档、历史归档、GitHub Release 链接）与 CHANGELOG（顶部、版本索引、v4.24.1 小节）已同步
- [x] 源码包与工作区 46 个文件逐字节一致（SHA-256 对比），zip 完整性校验通过
- [x] 本地 git 提交（v4.24.1，`7f2effa`）
- [x] push main（`712604f..3260526`）+ 推送 tag `v4.24.1` + 创建 GitHub Release 并上传 5 个附件（2027-01-02，Release id 507217343）
- [x] 发布后回填：本文件状态改「已发布」、RELEASE_NOTES 状态更新并替换附件、README/CHANGELOG 顶部链接改到 v4.24.1 发布页
