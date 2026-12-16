<div align="center">

# ProgrammableRES — STM32G474 程控电阻箱 & 上位机

**100 Ω ~ 500 kΩ · 100 Ω 步进（5000 档）· 1% 精度 · 15 路继电器串联旁路 · 板载 SCGUI 彩屏 · Rust/Tauri 上位机**

[![MCU](https://img.shields.io/badge/MCU-STM32G474CBT6%20168MHz-2dc482?style=flat-square)](#一项目简介与核心亮点)
[![Range](https://img.shields.io/badge/Range-100Ω%20~%20500kΩ%20(1%25)-0ea5e9?style=flat-square)](#一项目简介与核心亮点)
[![Host](https://img.shields.io/badge/Host-Rust%20%2B%20Tauri%20v2%20%2B%20Three.js-f59e0b?style=flat-square)](#二动态效果与实板渲染展示)
[![License](https://img.shields.io/badge/License-Apache--2.0-6366f1?style=flat-square)](LICENSE)

<br/>

<img src="Media/pcb_hero_dark_2k.png" alt="ProgrammableRES 3D PCB 深色工业棚拍主视觉" width="92%" />

</div>

---

## 一、项目简介与核心亮点

**ProgrammableRES** 是一套面向嵌入式硬件调试、传感器仿真（如 NTC 热敏电阻 / 分压网络）及自动化产测场景打造的**开源程控电阻系统（1% 精度）**，涵盖 STM32G474 下位机固件、USB CDC 二进制通信协议、USART1 命令行调试终端以及 Rust + Tauri v2 跨电脑免安装上位机。

### 1. 15 路继电器串联拓扑（1% 精度）与零功耗开机
- **规范最小误差权码**：固定串入 `R1 = 100 Ω`，15 路 `HRS1H` 继电器（`RLY1 ~ RLY15` 对应 `CTRL_1 ~ CTRL_15`）经双路 `ULN2803A` 驱动，按 **1-2-3-3（×100Ω / ×1kΩ / ×10kΩ）与 1-1-2（×100kΩ）** 权码串联旁路，实现 `100 Ω ~ 500 kΩ`（`100 Ω` 步进，共 `5000` 档，`1%` 电阻精度）程控输出，编码算法自动选择串入电阻最少的规范组合。
- **默认开机 `500.0 kΩ` 零吸合**：常闭串联拓扑下默认全释放（`00/15`、`0x0000`），待机线圈功耗 **0 mA**，避免长时间上电发热与浪涌；支持自由切换「恢复上次 / 1 kΩ / 500 kΩ」三种开机策略。
- **片内 Flash 掉电持久化**：通过自定义分散加载脚本 [ProgrammableRES_custom.sct](ProgrammableRES/MDK-ARM/ProgrammableRES_custom.sct) 独立保留 Flash 顶部 `4 KB` 参数区，自动适配 `DBANK=1/0`，结合版本号与硬件 `CRC16` 校验确保参数掉电安全。

### 2. 板载 SCGUI 翡翠绿工业 UI + 16-bit HalfWord SPI DMA
- **双缓冲 16-bit SPI DMA 推屏**：基于裁剪版 **SCGUI** + `0.96"` `ST7735S`（`160×80` IPS），采用双缓冲 PFB 与 `SPI1` **16-bit HalfWord DMA @ 10.5 MHz**（仅在 `TFT_CS = HIGH` 时安全切换 8/16-bit 并以 `0x002C` 发送 `NOP + RAMWR`），免 CPU 字节序翻转、零撕裂且不阻塞通信。
- **五页闭环交互 & 4bpp 抗锯齿字库**：内置主调阻屏、4 图标斜切渐变启动台（含 5×3 实时 15 路继电器棋盘格）、快捷阻值预设、功能设置（含 SCGUI 原生 Toggle 反显开关）及 15 路继电器实时矩阵；全部中英文与大号等宽读数均为自制 4bpp 抗锯齿字库。
- **EC11 双沿 EXTI 正交解码**：`PA0 / PA1` 采用双沿 EXTI 中断 + 格雷码正交查表（微秒级捕获、抗机械抖动与 RC 充放电不对称），`PA2` 按键支持 20 ms 消抖短按/长按，并支持 `ec11` 串口命令实时诊断引脚电平与中断计数。

### 3. 双通道独立通信与三端实时同步
- **USB FS CDC ACM（上位机专用）**：基于 **CherryUSB** FSDEV 协议栈与 `HSI48 + CRS` 自动校准，承载 **二进制主从协议 V1.0**（`0xAA 0x55` 帧头 + STM32 硬件 `CRC-16/MODBUS` 校验 + 50 ms 超时恢复 + `EVT_RES_CHANGED` 设备主动事件推送 + 前面板防误触锁定）。
- **USART1 DMA + IDLE（CherrySH 命令行）**：独立物理串口交互终端，支持指令补全、历史回溯及 `res / step / relay / config / save / load / factory / info / ec11` 全套运维与产测命令。
- **三端强一致**：板载 EC11 旋钮、USB 上位机、USART1 CherrySH 任一端修改阻值，硬件继电器、板载彩屏与上位机 3D 视图毫秒级自动同步。

### 4. Rust + Tauri v2 上位机
- **单文件绿色免安装**：纯 Rust 后端 + 零外链离线前端，编译为单个 `programmable-res-host.exe`（约 `9.95 MB`），Windows 10/11 拷贝即用。
- **3D 实板视图与继电器联动**：基于原板 CAD 模型转换轻量化全彩 `pcb.glb`，校准 34 种材质的金属/阻焊 PBR 属性；15 颗 3D 继电器与实物同步变色（旁路翡翠绿发光 + 320 ms 切换瞬态脉冲 / 串入金黄塑料）、支持悬停提示与点击直控，左下角同步渲染板载 `0.96"` 迷你屏幕，支持 `等轴测 / 俯视 / 正视` 一键切换与自由轨道缩放。
- **现代化操控与自动化工步引擎**：支持全 COM 口主动握手扫描、本地协议仿真器、工业旋钮（鼠标滚轮 / 拖拽 / 方向键调阻）、15 档经典实验室阻值直达、深色/明亮双主题切换，以及支持「保持末步 / 循环执行」「JSON & CSV 导入导出」「启动时自动联动 3D 视图」的完整自动化工步编排。

---

## 二、动态效果与实板渲染展示

### 1. 上位机工步模式启动 → 自动跳转 3D PCB 联动演示
> 在「工步」页一键启动多档位测试序列后，自动锁定板载旋钮并跳转至「运行」3D 视口：左上角弹出毛玻璃联动进度浮条，15 颗 3D 继电器、板载 0.96" 迷你屏、旋钮发光弧与经典阻值逐档同步动作。

<div align="center">
  <img src="Media/host_sweep_to_3d.gif" alt="上位机工步模式联动 3D PCB 实时演示" width="90%" />
</div>

### 2. 3D 实板 360° 环绕与 15 路继电器动态切阻演示
> 按固件真实 1-2-3-3 / 1-1-2 权码依次切换 `500kΩ → 200kΩ → 100kΩ → 47kΩ → 10kΩ → 4.7kΩ → 1kΩ → 100Ω`，实时观察继电器旁路吸合与板载屏幕同步显示。

<div align="center">
  <img src="Media/pcb_showcase_360.gif" alt="3D PCB 360度环绕与继电器动态切阻" width="84%" />
</div>

### 3. 多视角 2K 棚拍宣传图（浅色棚拍 & 正俯视布局）

<table>
  <tr>
    <td width="50%" align="center">
      <img src="Media/pcb_hero_light_2k.png" alt="浅色极简白棚主视觉" width="100%" /><br/>
      <sub>浅色极简白棚主视觉（10.0 kΩ · 07/15 吸合）</sub>
    </td>
    <td width="50%" align="center">
      <img src="Media/pcb_top_showcase_2k.png" alt="正俯视继电器与接口总览" width="100%" /><br/>
      <sub>正俯视技术总览（K1~K15 权码分布 · 47.0 kΩ）</sub>
    </td>
  </tr>
</table>

---

## 三、快速上手与现成产物下载

如果你只想直接体验或烧录，无需搭建编译环境，直接使用仓库内置的 [Release/](Release/) 产物即可：

- **Windows 上位机（免安装直接运行，内置仿真模式）**：[Release/programmable-res-host.exe](Release/programmable-res-host.exe)
- **STM32G474 下位机烧录固件（Keil AC6 V6.24 编译，0 Error 0 Warning）**：[Release/ProgrammableRES.hex](Release/ProgrammableRES.hex)

### 硬件连接与基本操作
1. **USB Type-C（上位机口）**：插上电脑后打开 `programmable-res-host.exe`，点击「扫描」即可自动握手识别 COM 口（无硬件时可点「仿真」直接体验全部 3D 与工步功能）。
2. **板载 EC11 旋钮**：旋转调节阻值或移动光标，短按切换步进位/确认，长按呼出 4 图标启动台或返回上级页面。
3. **USART1 调试口**：`115200 8N1` 连接串口终端，发送回车即可唤醒 CherrySH 命令行（输入 `help` 查看全部指令）。

### 从源码自行编译
- **下位机固件**：使用 **Keil MDK-ARM（ARM Compiler V6）** 打开 [ProgrammableRES/MDK-ARM/ProgrammableRES.uvprojx](ProgrammableRES/MDK-ARM/ProgrammableRES.uvprojx) 直接编译（资源占用：Flash `94.2 KB / 124 KB`，RAM `33.5 KB / 128 KB`）。
- **桌面上位机**：安装 Rust 工具链后，在 `ProgrammableRES-Host/src-tauri` 目录执行：
  ```bash
  cargo build --release
  ```
  生成单文件可执行程序位于 `ProgrammableRES-Host/src-tauri/target/release/programmable-res-host.exe`。

---

## 四、仓库目录结构

```text
ProgrammableRES/
├── ProgrammableRES/          # STM32G474CBT6 下位机工程（CubeMX + Keil AC6）
│   ├── Core/                 # 外设初始化与中断入口 (SPI1/DMA/USART1/USB/CRC/TIM17)
│   ├── Drivers/              # STM32G4xx HAL 驱动与 CMSIS
│   ├── MDK-ARM/              # Keil 工程文件与自定义 4KB 保留区分散加载脚本 (.sct)
│   └── User/                 # 应用层与第三方开源库（CubeMX 重新生成安全隔离）
│       ├── app/              # 片内 Flash 参数掉电存储与硬件 CRC16 校验
│       ├── ec11/             # EC11 双沿 EXTI 格雷码正交解码与按键状态机
│       ├── prog_res/         # 15 路继电器权码算法与 GPIO 驱动
│       ├── st7735/           # ST7735S 16-bit HalfWord SPI+DMA 双缓冲驱动
│       ├── ui/               # SCGUI 翡翠绿工业五页 UI、4bpp 字库与图标库
│       ├── shell/            # CherrySH USART1 DMA+IDLE 移植与运维命令集
│       ├── usb_cdc/          # CherryUSB CDC ACM 移植与二进制通信协议 V1.0
│       └── CherrySH / CherryUSB / SCGUI
├── ProgrammableRES-Host/     # Rust + Tauri v2 + Three.js 桌面上位机工程
│   ├── src-tauri/src/        # Rust 串口协议栈、设备扫描发现、仿真器与工步管理
│   └── ui/                   # 离线前端 UI、Three.js r170 与轻量化实板 models/pcb.glb
├── Doc/                      # 完整中文使用手册、通信协议与移植方案
├── Media/                    # 2K 棚拍宣传图与 3D/上位机联动演示 GIF
├── Release/                  # 预编译独立发布产物 (ProgrammableRES.hex + exe)
├── LICENSE                   # Apache-2.0 开源协议
└── README.md
```

---

## 五、完整文档索引

全部中文指南均支持浏览器或 Markdown 阅读器直接打开：

| 文档 | 说明 |
| :--- | :--- |
| [UI操作指南.html](Doc/UI操作指南.html) | 板载 0.96" IPS 屏幕操作手册（内置 1:1 可交互网页模拟器与五页预览） |
| [上位机使用指南.html](Doc/上位机使用指南.html) | ProgrammableRES Studio 桌面控制台图文使用指南 |
| [CherrySH使用指南.html](Doc/CherrySH使用指南.html) | USART1 串口命令行运维与产测命令速查手册 |
| [上位机通信协议文档.md](Doc/上位机通信协议文档.md) | USB CDC 二进制协议 V1.0 完整帧结构、CRC16 规则与 16 条指令定义 |
| [程控电阻板_原理图驱动对照表.html](Doc/程控电阻板_原理图驱动对照表.html) | 15 路继电器 `CTRL_1~15` 引脚映射、阻值权码与硬件对照表 |
| [CherryUSB_CDC移植方案.md](Doc/CherryUSB_CDC移植方案.md) | STM32G474 FSDEV 移植 CherryUSB CDC 架构说明 |
| [CherrySH移植方案.md](Doc/CherrySH移植方案.md) | CherrySH 移植与 Keil 自定义 `.sct` 分散加载配置说明 |

---

## 六、项目开发成员与硬件开源

<div align="center">
<table>
  <tr>
    <td align="center" width="280">
      <img src="Media/avatar_wow.png" width="96" height="96" alt="WOW" /><br />
      <strong>WOW</strong><br />
      <sub>硬件开发 · 原理图 / PCB / 3D 结构设计</sub><br />
      <sub>硬件开源地址：<i>暂定（待发布后补充）</i></sub>
    </td>
    <td align="center" width="280">
      <img src="Media/avatar_mouse.png" width="96" height="96" alt="大肚腩小鼠鼠" /><br />
      <strong>大肚腩小鼠鼠</strong><br />
      <sub>软件开发 · STM32 固件 / SCGUI / 协议栈 / Rust 上位机</sub><br />
      <sub>负责下位机、上位机与配套文档维护</sub>
    </td>
  </tr>
</table>
</div>

---

## 七、开源致谢

本项目秉承开源精神，衷心感谢以下优秀开源项目及其作者的贡献：

| 开源项目 / 组件 | 仓库地址 | 开源协议 | 在本项目中的用途 |
| :--- | :--- | :--- | :--- |
| **SCGUI** | https://gitee.com/li_yucheng/scgui | MIT / Apache-2.0 | 轻量级嵌入式 GUI 引擎（双缓冲 PFB 切片、抗锯齿绘制、4bpp 字体与控件） |
| **CherryUSB** | https://github.com/cherry-embedded/CherryUSB | Apache-2.0 | STM32G4 FSDEV 全速 USB 设备协议栈与 CDC ACM 虚拟串口 |
| **CherrySH** | https://github.com/cherry-embedded/CherrySH | Apache-2.0 | 嵌入式交互式 Shell 命令行与 Readline 行编辑引擎 |
| **stm32-st7735** | https://github.com/afiskon/stm32-st7735 | MIT | ST7735S 驱动基础（本项目扩展了 16-bit HalfWord SPI DMA 双缓冲推屏） |
| **Tauri v2** | https://github.com/tauri-apps/tauri | MIT / Apache-2.0 | 轻量跨平台 Rust 桌面上位机应用框架 |
| **serialport-rs** | https://github.com/serialport/serialport-rs | MPL-2.0 | Rust 串口枚举与 USB CDC 通信底层驱动 |
| **Three.js** | https://github.com/mrdoob/three.js | MIT | 离线 WebGL2 3D PCB 模型渲染与材质/轨道交互引擎 |
| **LVGL** | https://github.com/lvgl/lvgl | MIT | 采用其 `lv_font_fmt_txt` 4bpp 抗锯齿字库编码格式 |

---

## 八、开源协议

本项目软件部分（下位机应用代码与上位机源码）采用 **[Apache License 2.0](LICENSE)** 开源协议，第三方依赖库遵循各自上游开源协议。欢迎 Star、Fork 与二次开发！
