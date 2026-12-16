# ProgrammableRES — STM32G474 程控电阻箱

基于 **STM32G474CBT6**（Cortex-M4 @ 168 MHz，128 KB Flash / 128 KB SRAM）实现的 **100 Ω ~ 500 kΩ（100 Ω 步进，1% 精度）** 15 路继电器程控电阻系统。具备**板载 0.96" IPS 翡翠绿工业 UI**、**USB CDC 高速二进制上位机协议 + Rust/Tauri 上位机**、**USART1 独立 CherrySH 调试命令行**以及**硬件 CRC16 Flash 掉电存储**。

---

## 一、项目特点

### 1. 15 路继电器串联拓扑（1% 精度）与零功耗开机
- **规范最小误差权码**：固定串入 `R1 = 100 Ω`，15 路继电器（`RLY1 ~ RLY15` 对应 `CTRL_1 ~ CTRL_15`）按 **1-2-3-3（百/千/万位）与 1-1-2（十万位）** 权码编排；算法自动求解**串入电阻数量最少**的规范组合，降低误差累积。
- **默认开机 `500.0 kΩ` 全释放**：常闭串联拓扑下，开机默认全继电器释放（`00/15`、`0x0000`），线圈待机功耗 **0 mA**，避免长时间上电发热与浪涌；支持在菜单或上位机自由切换「恢复上次 / 1kΩ / 500kΩ」开机策略。

### 2. SCGUI + 16-bit HalfWord SPI DMA 现代嵌入式 UI
- **上位机同款翡翠绿工业暗色 HMI**：深炭黑画布（`#121518`）、圆角描边卡片（`#1F242A`）、工业翡翠绿主色（`#2DC482` / `#3EE29B`）、琥珀步进光标（`#F59E0B`）与冰蓝数据色（`#38BDF8`）。
- **4 图标斜切渐变启动台 + 5 页面闭环交互**：
  - **主调阻屏**：24px 等宽 4bpp 抗锯齿主读数、选中位琥珀下划线、Bayer 抖动翡翠渐变量程条、步进/吸合双胶囊、底部 15 路实时遥测条与 `USB / 锁定 / 运行` 状态徽章。
  - **4 图标斜切启动台**：4 枚带 6px 斜切倒角与对角渐变的 4bpp 抗锯齿图标卡（阻值控制 / 快捷阻值 / 功能设置 / 继电器图）+ 底部 `[OK]` 键帽 + **5×3 实时 15 路继电器棋盘格**。
  - **快捷阻值 / 功能设置 / 15 路继电器矩阵**：支持 7 档常用阻值一键切换、SCGUI 原生抗锯齿 Toggle 反显开关、边旋边看 15 路继电器实时切换。
- **高效无撕裂 16-bit DMA 刷新**：基于 SCGUI 双缓冲 PFB（`12.8 KB`）+ `SPI1` 16-bit HalfWord DMA（10.5 MHz，全程仅在 `TFT_CS = HIGH` 时切换 8/16-bit 并以 `0x002C` 发送 `NOP + RAMWR`），免 CPU 字节序翻转、不阻塞 USB 与串口通信。
- **3 套自制 4bpp 抗锯齿字库**：12px 中英混合字库 + 9px 紧凑工业标签字库 + 24px 等宽主读数字库，全部 4bpp 抗锯齿合计仅占约 11 KB Flash。

### 3. 双通道独立通信与三端实时同步
- **USB FS CDC ACM（上位机专用）**：基于 CherryUSB FSDEV 驱动与硬件 `HSI48 + CRS` 自动校准，承载 **二进制通信协议 V1.0**（16 条完整指令 + STM32 硬件 `CRC-16/MODBUS` 校验 + 50 ms 帧超时恢复 + `EVT_RES_CHANGED` 实时主动推送 + 面板防误触锁定）。
- **USART1 DMA + IDLE（CherrySH 调试终端）**：独立物理串口命令行，支持登录鉴权、指令补全、历史回溯及 `res / relay / info / save / load / boot / invert / reset` 等全套运维指令。
- **三端状态一致性**：板载 EC11 旋钮、USB 上位机、USART1 CherrySH 任一端改阻后，屏幕、硬件继电器与上位机界面毫秒级自动同步。

### 4. 配套现代化桌面上位机（`../ProgrammableRES-Host`）
- 基于 **Rust + Tauri v2** 构建，单文件绿色免安装（Windows 10/11 直接运行）。
- 支持 **COM 口自动扫描识别设备**、交互式 15 路继电器 SVG 拓扑图、圆形阻值调节盘、**多工步自动序列执行**（支持保持末步 / 循环运行，JSON/CSV 导入导出与本地保存）、设备 Flash 配置及原始 HEX 协议调试器。

### 5. 工业级工程规范与资源裕量
- **Flash 掉电保护**：自定义分散加载脚本 [ProgrammableRES_custom.sct](MDK-ARM/ProgrammableRES_custom.sct) 明确保留顶部 4 KB 参数区，固件代码永不覆盖用户参数，自动兼容 STM32G474 `DBANK=1`（2 KB/页）与 `DBANK=0`（4 KB/页）并带硬件 CRC16 校验与回读验证。
- **CubeMX 友好架构**：所有第三方开源库统一归档在 `User/` 目录下（不侵入 `Middlewares/`），STM32CubeMX 重新生成代码不会误删第三方库。
- **资源占用（Keil AC6 V6.24，`0 Error, 0 Warning`）**：
  - Flash：`93.51 KB / 124.0 KB`（剩余 `30.49 KB`，末 4 KB 专供参数存储）
  - RAM：`33.48 KB / 128.0 KB`（含 `12.8 KB` 双缓冲 DMA PFB，剩余 `94.52 KB`）

---

## 二、开源致谢与使用的库

本项目秉承开源精神，站在诸多优秀开源项目的肩膀上构建。衷心感谢以下开源项目及其作者的贡献：

| 开源库 / 组件 | 仓库地址 | 开源协议 | 在本项目中的用途 | 本地路径 |
| :--- | :--- | :--- | :--- | :--- |
| **SCGUI** | https://gitee.com/li_yucheng/scgui | MIT / Apache-2.0（详见上游） | 轻量级嵌入式 GUI 引擎（双缓冲 PFB 切片、抗锯齿圆角/渐变纹理、4bpp LVGL 字体与拨动开关/进度条绘制） | `User/SCGUI/` |
| **CherryUSB** | https://github.com/cherry-embedded/CherryUSB | Apache-2.0 | STM32G4 FSDEV USB 全速设备协议栈与 CDC ACM 虚拟串口实现（上位机高速二进制协议通道） | `User/CherryUSB/` |
| **CherrySH** | https://github.com/cherry-embedded/CherrySH | Apache-2.0 | 嵌入式交互式 Shell 命令行与 Readline 行编辑引擎（USART1 调试/运维终端） | `User/CherrySH/` |
| **stm32-st7735** | https://github.com/afiskon/stm32-st7735 | MIT | ST7735S 0.96" 160×80 IPS 屏幕初始化与底层驱动基础（本项目扩展了 16-bit HalfWord SPI DMA 推屏） | `User/st7735/` |
| **Tauri v2** *(配套上位机)* | https://github.com/tauri-apps/tauri | MIT / Apache-2.0 | 跨平台轻量桌面上位机框架（`../ProgrammableRES-Host`） | `../ProgrammableRES-Host/` |
| **serialport-rs** *(配套上位机)* | https://github.com/serialport/serialport-rs | MPL-2.0 | Rust 串口枚举与 USB CDC 通信底层驱动 | `../ProgrammableRES-Host/` |

> **注**：字体编码格式兼容 [LVGL](https://github.com/lvgl/lvgl)（MIT）的 `lv_font_fmt_txt` 4bpp 规范，由 SCGUI 内置解码器直接渲染。

---

## 三、目录结构

```text
ProgrammableRES/
├── Core/                     # STM32CubeMX 生成的外设初始化与中断入口 (main.c / spi.c / usart.c / crc.c ...)
├── Drivers/                  # STM32G4xx HAL 驱动与 CMSIS
├── MDK-ARM/                  # Keil MDK-ARM (AC6 V6.24) 工程与自定义分散加载脚本 (.sct)
├── User/
│   ├── app/                  # 掉电参数 Flash 存储与硬件 CRC16 校验 (app_storage)
│   ├── CherrySH/             # CherrySH 命令行核心库
│   ├── CherryUSB/            # CherryUSB 设备栈与 FSDEV 移植层
│   ├── ec11/                 # EC11 旋转编码器消抖与短按/长按状态机
│   ├── prog_res/             # 15 路继电器权码算法与 GPIO 驱动 (1-2-3-3 / 1-1-2)
│   ├── SCGUI/                # SCGUI 核心渲染引擎与精选控件 (sc_config.h 裁剪配置)
│   ├── shell/                # USART1 DMA+IDLE 适配与自定义运维命令集
│   ├── st7735/               # ST7735S 驱动（含 16-bit HalfWord DMA 刷屏）
│   ├── ui/                   # 翡翠绿工业 UI、4 图标启动台、4bpp 抗锯齿字库与图标库
│   └── usb_cdc/              # CherryUSB CDC 适配与上位机二进制协议 V1.0 实现
```

> 完整使用手册与技术文档位于上级目录 `../Doc/`，独立发布产物位于 `../Release/`。

---

## 四、快速上手与文档索引

- **编译与烧录**：使用 **Keil MDK-ARM (ARM Compiler V6)** 打开 [MDK-ARM/ProgrammableRES.uvprojx](MDK-ARM/ProgrammableRES.uvprojx) 直接编译，输出固件位于 `MDK-ARM/ProgrammableRES/ProgrammableRES.hex`。
- **硬件接口**：
  - **EC11 编码器**：旋转调阻 / 滚动菜单，短按切步进位或确认，长按打开 4 图标启动台或返回。
  - **USB Type-C**：连接电脑运行 `ProgrammableRES Studio` 上位机（自动扫描识别 COM 口）。
  - **USART1**：`115200 8N1` 连接串口终端，回车唤醒进入 CherrySH 命令行。
- **使用手册**（均支持浏览器直接打开）：
  - [板载屏幕 UI 操作指南（含交互模拟器）](../Doc/UI操作指南.html)
  - [上位机使用指南](../Doc/上位机使用指南.html)
  - [CherrySH 命令行使用指南](../Doc/CherrySH使用指南.html)
  - [上位机通信协议文档 V1.0](../Doc/上位机通信协议文档.md)
  - [程控电阻板原理图驱动对照表](../Doc/程控电阻板_原理图驱动对照表.html)
