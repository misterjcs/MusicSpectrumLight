# 音乐频谱灯 v4.23.16 发布说明

- 仓库：<https://github.com/misterjcs/MusicSpectrumLight>
- 发布页：<https://github.com/misterjcs/MusicSpectrumLight/releases/tag/v4.23.16>
- 发布日期：2027-01-01
- 目标硬件：STM32F103C8T6（LQFP48, 64KB Flash / 20KB SRAM, 72MHz）
- 硬件标识：`C8-I2S2-TOUCH-SPI`
- 固件版本宏：`FW_VERSION = 4.23.16`（[`include/board_config.h`](https://github.com/misterjcs/MusicSpectrumLight/blob/main/include/board_config.h)）
- 许可：MIT License（Copyright (c) 2026 misterjcs，见仓库根 [`LICENSE`](https://github.com/misterjcs/MusicSpectrumLight/blob/main/LICENSE)）
- 文档说明：本说明及 [README](https://github.com/misterjcs/MusicSpectrumLight/blob/main/README.md) / [CHANGELOG](https://github.com/misterjcs/MusicSpectrumLight/blob/main/CHANGELOG.md) 由 AI 助手（WorkBuddy）依据源码与调试记录整理生成，经作者审核

## 归档文件

| 文件 | 说明 |
|---|---|
| [`music-spectrum-light_v4.23.16_c8t6.bin`](https://github.com/misterjcs/MusicSpectrumLight/releases/download/v4.23.16/music-spectrum-light_v4.23.16_c8t6.bin) | 可直接烧录的固件（烧录地址 0x08000000，17244 B） |
| [`music-spectrum-light_v4.23.16_c8t6.elf`](https://github.com/misterjcs/MusicSpectrumLight/releases/download/v4.23.16/music-spectrum-light_v4.23.16_c8t6.elf) | 含符号的 ELF，用于调试/反查 RAM 变量 |
| [`source_v4.23.16.zip`](https://github.com/misterjcs/MusicSpectrumLight/releases/download/v4.23.16/source_v4.23.16.zip) | 源码快照（`include/ ld/ src/ docs/ platformio.ini README.md CHANGELOG.md LICENSE`） |
| [`SHA256SUMS.txt`](https://github.com/misterjcs/MusicSpectrumLight/releases/download/v4.23.16/SHA256SUMS.txt) | 固件/源码 SHA-256 校验值 |
| [`RELEASE_NOTES.md`](https://github.com/misterjcs/MusicSpectrumLight/releases/download/v4.23.16/RELEASE_NOTES.md) | 本说明 |

固件 SHA-256：
`d41279130ee6771543dae4c4bb4506fb71583597f9862a49cdd8831dfa56bf7f`

## 本系列主要变化（相对 v4.22.0）

### 硬件扩容（v4.23.0）
- 灯柱 84 颗（14 圈）→ **96 颗（每圈 6 颗 × 16 圈）**，瀑布 14 行 → 16 行，单柱/重力球按新几何重新标定。

### 频谱观感迭代（v4.23.1 ~ v4.23.16，全部实灯验证）
- **自适应量程（autoGain）**：真峰值保持（瞬时上跳、3 s 慢落）+ 全频段共享峰值，替代固定量程——大音量不再常亮顶满，小音量自动收窄量程保持可见；
- **相对峰值门限**：频谱1/3 低于最近峰值 1/3 直接熄灭、频谱2 独立 1/4 门限——弱频段压灭、强频段拉开层次，宽频音乐下不均匀常亮；
- **频谱2 重做**：取音宽化为全频段（bin 2..126 ≈ 69 Hz ~ 4.32 kHz，各风格音乐普适）+ 独立对称 200 ms 包络 + 低端迟滞 + 基础亮灯；量程下限单列 700，**安静背景只有人声时也能正常起柱**（v4.23.16）；
- **频谱3**：高度增益 140% → 200%，落底保持约 20% 常亮；
- **频谱1**：底圈（最新一行）始终保持约 20% 微亮基础亮灯；旧行衰减加强（顶部约 0.53×）；
- **定版走查修复**：按键消抖重写（原始电平任何变化都重置窗口、稳定 30 ms 才确认，毛刺/触摸抖动不再当真）；麦克风自检恢复成功后重试计数清零。

## 功能范围（5 种模式，与 v4.22.0 一致）

双击循环：常亮 → 流动 → 频谱1（瀑布）→ 频谱2（单柱 + 重力峰值）→ 频谱3（重力球）→ 常亮。

- 单击：配色循环（暖白 / 中性白 / 冷白 / 彩虹 / 马卡龙 / 多巴胺）
- 长按：亮度 5 档（20/40/60/80/100%）
- 超长按：灯带总开关
- 参数（配色/模式/亮度/开关）写 Flash 双备份区，掉电保持

## 二次创作来源

- 托柱 LED 套件：MakerWorld <https://makerworld.com.cn/zh/models/606315>（profileId-551479）
- 「沙丘」灯罩：MakerWorld <https://makerworld.com.cn/zh/models/1099397>（作者 JustPrintIt），第三方模型，遵循原页面许可

## 版本记录（v4.23.0 以来）

| 版本 | 内容 |
|---|---|
| v4.23.0 | 灯柱扩容 84→96 颗（16 圈），频谱几何重标定 |
| v4.23.1~2 | 自适应量程引入；改真峰值保持 + 共享峰值 |
| v4.23.3 | 相对峰值门限（1/6）替代固定下限，宽频音乐拉开层次 |
| v4.23.4~9 | 频谱2 去闪/对称包络/基础亮灯/峰值环恢复/幅度加大/提速 |
| v4.23.10 | 频谱3 增益 140% + 落底常亮 |
| v4.23.11 | 频谱1 宽频音乐防常亮：门限收紧 1/3 + 瀑布衰减加强 |
| v4.23.12 | 频谱1 基础亮灯 + 频谱2 宽频化 + 全量代码走查（消抖/重试计数） |
| v4.23.13 | 频谱1 底圈常亮微光 |
| v4.23.14 | 频谱3 高度增益 200% |
| v4.23.15 | 频谱2 上沿补齐 bin 2..126（4.32 kHz） |
| **v4.23.16** | **频谱2 小声人声不起柱修复（量程下限 700/底噪扣除 900/点亮迟滞 70）+ 定版走查（key.c 消抖窗口重置）** |

完整版本记录（v4.1.0 ~ v4.23.16）见 [`CHANGELOG.md`](https://github.com/misterjcs/MusicSpectrumLight/blob/main/CHANGELOG.md)。

## 资源占用（v4.23.16）

- Flash：17244 B（占 64KB 的 26.3%），程序区 0x08000000~0x0800F7FF，末 2 页留参数双备份（0x0800FC00 / 0x0800FE00）
- RAM：静态 9516 B（46.5%）+ `.ramfunc` 688 B ≈ 10204 B，主栈保留 1536 B
- 构建：PlatformIO + arm-none-eabi-gcc，0 error / 0 warning；ST-Link 烧录 Verify OK
