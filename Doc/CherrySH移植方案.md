# CherrySH 移植方案文档（ProgrammableRES / STM32G474CBT6）

> **适用工程**：`ProgrammableRES`（STM32G474CBT6，128 KB Flash / 128 KB RAM，裸机架构）  
> **工具链**：STM32CubeMX 6.18.1 + Keil MDK-ARM（ARM Compiler 6 / `armclang`）  
> **参考仓库**：[cherry-embedded/CherrySH](https://github.com/cherry-embedded/CherrySH)  
> **目标通道**：优先 **USART1（PA9/PA10，115200 8N1，已配 DMA1 Ch2/Ch3）**；后续可无缝切换/扩展至 USB CDC

---

## 1. 移植目标与系统架构

将轻量级嵌入式 Shell **CherrySH** 以 **裸机非阻塞模式（`CONFIG_CSH_NOBLOCK = 1`）** 移植到当前程控电阻板工程中，实现：
- 通过串口终端（MobaXterm / TeraTerm / PuTTY 等支持 VT100 的工具）交互式控制程控电阻；
- 支持 **TAB 命令补全**、**↑/↓ 历史记录**、**光标编辑**、**`help` 帮助**；
- Shell 修改阻值/参数后，调用 `UI_NotifyResistanceChanged()` **实时联动 ST7735 中文界面刷新**；
- 与现有的 `UI_Process()`（EC11 + ST7735）和平共存，串口无输入时 `shell_process()` 立即返回，**不阻塞按键与屏幕刷新**。

### 系统协同数据流

```mermaid
flowchart LR
    PC["PC 终端 (MobaXterm/PuTTY)"] <-->|"USART1 115200 8N1"| UART["HAL USART1 + DMA1 Ch2/Ch3"]
    UART -->|"ReceiveToIdle DMA ISR"| RB["RX 环形缓冲区 (512B)"]
    RB -->|"csh_sget_cb (非阻塞)"| CSH["CherrySH (chry_shell_task_repl/exec)"]
    CSH -->|"csh_sput_cb"| UART
    CSH -->|"res / step / relay"| PRES["User/prog_res (15路继电器)"]
    CSH -->|"save / load / factory"| FLASH["User/app/app_storage (Flash+CRC16)"]
    CSH -->|"UI_NotifyResistanceChanged()"| UI["User/ui (ST7735 160x80 中文UI)"]
    EC11["User/ec11 (TIM17 1ms)"] --> UI
    UI --> PRES
```

---

## 2. 源码裁剪与目录规划

从 CherrySH 仓库仅抽取裸机必需文件，**不要**引入 `samples/`、`cherryrl/example.c` 及依赖 CherryUSB 的 `builtin/lsusb.c`。

推荐目录结构：

```text
ProgrammableRES/
├── Middlewares/CherrySH/              # CherrySH 原始库源码（尽量保持原样）
│   ├── csh.h
│   ├── chry_shell.h
│   ├── chry_shell.c
│   ├── builtin/
│   │   ├── help.c                     # 内置 help 命令（必选）
│   │   ├── clear.c                    # 内置 clear 清屏命令（推荐）
│   │   └── shsize.c                   # 查看终端行列尺寸（可选）
│   └── cherryrl/
│       ├── chry_readline.h
│       ├── chry_readline.c
│       ├── chry_readline_config.h
│       └── chry_readline_keycode.h
└── User/shell/                        # 本工程移植适配层与业务命令
    ├── csh_config.h                   # CherrySH 功能裁剪与 AC6 兼容宏
    ├── shell_port.h                   # 对外接口：Shell_Init / Shell_Process / Shell_Printf
    ├── shell_port.c                   # USART1 DMA 环形缓冲、sput/sget、FSymTab 绑定
    └── shell_cmds.c                   # 程控电阻专属命令（res/step/relay/save/info）
```

> **关于 `chry_ringbuffer`**：CherrySH 示例中引用了独立组件 `CherryRB`。为减少第三方依赖，在 `shell_port.c` 中内置约 40 行无锁单生产者/单消费者（SPSC）环形缓冲即可满足 USART1 中断写 + 主循环读，无需再拉取额外仓库。

---

## 3. CubeMX 与 Keil 工程关键改造（重点避坑）

### 3.1 栈与堆空间确认（已完成）

- **当前配置（已满足要求）**：
  - [ProgrammableRES.ioc](../ProgrammableRES/ProgrammableRES.ioc#L282-L294) 与 [startup_stm32g474xx.s](../ProgrammableRES/MDK-ARM/startup_stm32g474xx.s#L35-L46) 中已将 **`StackSize` 调整至 `0x2000`（8 KB）**、**`HeapSize` 调整至 `0x800`（2 KB）**。
- **评估**：CherrySH 的 `csh_printf()` 栈缓冲（`256 B`）+ TAB 补全栈数组（`96 B`）+ `vsnprintf` 与中断嵌套总栈深通常在 `1.5 ~ 2.5 KB` 以内，`8 KB` 栈空间余量非常充裕，**无需再调整**；同时 `csh_config.h` 中仍建议保持 `CONFIG_CSH_LNBUFF_STATIC = 1`。

### 3.2 Keil 链接器与分散加载文件配置（`FSymTab` / `VSymTab`）

CherrySH 通过自定义段自动注册命令与环境变量（见 `csh.h`）：
- `CSH_CMD_EXPORT*` → 放入只读段 **`FSymTab`**
- `CSH_RVAR_EXPORT*` → 放入只读段 **`VSymTab`**

在 Keil MDK-ARM（`__ARMCC_VERSION`）下，链接器自动提供符号：
```c
extern const int FSymTab$$Base;
extern const int FSymTab$$Limit;
extern const int VSymTab$$Base;
extern const int VSymTab$$Limit;
```

**必须完成以下两项配置之一（推荐两者同时配，最稳妥）**：

1. **Keil 链接器防裁剪（防止未直接引用的命令被 `--remove` 优化掉）**：
   - 打开 `Options for Target -> Linker -> Misc controls`，加入：
     ```text
     --keep=*(FSymTab) --keep=*(VSymTab)
     ```
2. **分散加载文件 [MDK-ARM/stm32g474xx_flash.sct](../ProgrammableRES/MDK-ARM/stm32g474xx_flash.sct) 显式固定段（可选增强）**：
   ```text
   LR_IROM1 0x08000000 0x0001F000  {    ; 124 KB 代码区（末尾预留 4 KB 给 Flash 参数页）
     ER_IROM1 0x08000000 0x0001F000  {
      *.o (RESET, +First)
      *(InRoot$$Sections)
      .ANY (+XO)
      .ANY (+RO)
     }
     FSymTab +0 ALIGN 4  {
      *(FSymTab)
     }
     VSymTab +0 ALIGN 4  {
      *(VSymTab)
     }
     RW_IRAM1 0x20000000 0x00020000  {
      .ANY (+RW +ZI)
     }
   }
   ```
   > **提示**：如采用自定义 `.sct`，请在 Keil 的 `Linker` 页取消勾选 `Use Memory Layout from Target Dialog`，并指向该 `.sct` 文件；同时顺手把 Flash 上限改为 `0x0001F000`，确保代码永远不会覆盖 `app_storage` 使用的末页。

### 3.3 Keil AC6 (`armclang`) 源码级适配坑（实测源码发现）

排查上游 `chry_shell.c` 发现两处与 Keil AC6 强相关的细节：

1. **`__weak` 宏未定义**：
   - `chry_shell.c` 第 79 / 111 / 151 行直接写了 `__weak`，未包含 CMSIS/HAL 头文件，在 AC6 下会报语法错误。
   - **零侵入解决办法**：在 `User/shell/csh_config.h` 顶部加入兼容宏（因为 `csh.h` 会最先包含 `csh_config.h`）：
     ```c
     #if defined(__ARMCC_VERSION) && (__ARMCC_VERSION >= 6010050)
     #ifndef __weak
     #define __weak __attribute__((weak))
     #endif
     #endif
     ```
2. **`strnlen` 链接符号缺失**：
   - `chry_shell.c` 第 65 行仅在 `#if defined(__CC_ARM)`（AC5）下提供了弱实现 `strnlen()`；Keil AC6 使用 Arm Standard C Library / MicroLIB 时同样不含 POSIX `strnlen`。
   - **解决办法**：在 `User/shell/shell_port.c` 中补充一份标准弱符号 `strnlen` 实现：
     ```c
     __attribute__((weak)) size_t strnlen(const char *s, size_t maxlen)
     {
         const char *p = (const char *)memchr(s, '\0', maxlen);
         return (p == NULL) ? maxlen : (size_t)(p - s);
     }
     ```

### 3.4 USART1 + DMA 接收模式建议

当前 [Core/Src/usart.c](../ProgrammableRES/Core/Src/usart.c#L112-L148) 已配置 `USART1`（115200 8N1）、`DMA1_Channel2 (RX)`、`DMA1_Channel3 (TX)` 与 `USART1_IRQn`。

| 接收方案 | CubeMX 是否需改动 | 特点与推荐度 |
| :--- | :--- | :--- |
| **方案 A（推荐）：`DMA_CIRCULAR` + `HAL_UARTEx_ReceiveToIdle_DMA`** | 将 `USART1_RX` DMA Mode 从 `Normal` 改为 **`Circular`** | 连续粘贴整段命令也不丢字节，DMA 硬件自动回绕，无需在 ISR 里重启 DMA |
| **方案 B（零 CubeMX 改动）：`DMA_NORMAL` + `HAL_UARTEx_ReceiveToIdle_DMA`** | **无需改 CubeMX** | 每次空闲/满帧触发回调，拷贝到 RX RingBuf 后立即重启 DMA（高速连续粘贴极端窗口下有极小概率丢 1 字节，日常交互完全够用） |
| **方案 C（最简单）：`HAL_UART_Receive_IT` 单字节中断** | **无需改 CubeMX** | 115200 bps 最高每秒 11.5k 次中断，代码最简，调试零门槛 |

> **中断优先级提醒**：当前 `USART1_IRQn` 优先级为 `0`，`TIM20_UP_IRQn`（HAL `uwTick`）优先级为 `15`。`csh_sput_cb` 仅在主循环（Thread Mode）调用 `HAL_UART_Transmit`，因此不会与 `TIM20` 死锁；但**严禁在任何中断服务函数内直接调用 `Shell_Printf()` 或 `HAL_UART_Transmit()`**。

### 3.5 Keil 工程添加文件与头文件路径

- **Include Paths** 新增：
  - `../Middlewares/CherrySH`
  - `../User/shell`
- **Source Groups** 新增：
  - `Middlewares/CherrySH`：`chry_shell.c`、`cherryrl/chry_readline.c`、`builtin/help.c`、`builtin/clear.c`
  - `User/Shell`：`shell_port.c`、`shell_cmds.c`

---

## 4. `csh_config.h` 推荐配置

创建 `User/shell/csh_config.h`，核心参数如下：

```c
#ifndef CSH_CONFIG_H
#define CSH_CONFIG_H

/* Keil AC6 兼容宏：解决 chry_shell.c 中裸用 __weak 的编译问题 */
#if defined(__ARMCC_VERSION) && (__ARMCC_VERSION >= 6010050)
#ifndef __weak
#define __weak __attribute__((weak))
#endif
#endif

#define CONFIG_CSH_DEBUG              0
#define CONFIG_CSH_DFTROW             25
#define CONFIG_CSH_DFTCOL             80

/* 交互增强功能 */
#define CONFIG_CSH_HISTORY            1     /* 支持 ↑/↓ 历史命令 */
#define CONFIG_CSH_COMPLETION         1     /* 支持 TAB 补全 */
#define CONFIG_CSH_MAX_COMPLETION     24    /* 栈占用 4 * 24 = 96B */
#define CONFIG_CSH_PROMPTEDIT         1     /* 彩色/可编辑提示符 */
#define CONFIG_CSH_PROMPTSEG          7
#define CONFIG_CSH_REFRESH_PROMPT     1
#define CONFIG_CSH_XTERM              0
#define CONFIG_CSH_NEWLINE            "\r\n"
#define CONFIG_CSH_SPACE              4

/* 裸机非阻塞核心配置（两者必须同时为 1） */
#define CONFIG_CSH_NOBLOCK            1
#define CONFIG_CSH_LNBUFF_STATIC      1
#define CONFIG_CSH_LNBUFF_SIZE        128
#define CONFIG_CSH_MULTI_THREAD       0

/* 路径、用户与参数限制 */
#define CONFIG_CSH_MAXLEN_PATH        64
#define CONFIG_CSH_MAXSEG_PATH        8
#define CONFIG_CSH_MAX_USER           1
#define CONFIG_CSH_MAX_ARG            8

/* 符号表与输出缓冲 */
#define CONFIG_CSH_SYMTAB             1
#define CONFIG_CSH_USER_CALLBACK      1
#define CONFIG_CSH_SIGNAL_HANDLER     0
#define CONFIG_CSH_PRINT_BUFFER_SIZE  256   /* 控制 csh_printf 栈占用 */
#define CONFIG_CSH_HELP               ""

#endif /* CSH_CONFIG_H */
```

---

## 5. 移植适配层设计（`User/shell/shell_port.c`）

### 5.1 必配系统环境变量（否则命令查找失败）

```c
#define __ENV_PATH "/sbin:/bin"
static const char ENV_PATH[] = __ENV_PATH;
CSH_RVAR_EXPORT(ENV_PATH, PATH, sizeof(__ENV_PATH));

#define __ENV_ZERO ""
static const char ENV_ZERO[] = __ENV_ZERO;
CSH_RVAR_EXPORT(ENV_ZERO, ZERO, sizeof(__ENV_ZERO));
```

### 5.2 非阻塞串口收发与初始化要点

1. **RX 缓冲**：512 字节 2 的幂次环形缓冲（`rx_buf[512]`，`head`/`tail` 用掩码 `& 0x1FFU` 维护，ISR 仅改 `head`，主循环仅改 `tail`，天然无锁）。
2. **DMA 接收回调**（若采用 `DMA_CIRCULAR` + `HAL_UARTEx_ReceiveToIdle_DMA`）：
   - 维护 `last_pos`，在 `HAL_UARTEx_RxEventCallback(huart, Size)` 中按 `Size` 与 `last_pos` 的差值处理回绕并写入 RX 环形缓冲。
   - 同时实现 `HAL_UART_ErrorCallback()`：清除 ORE/FE/NE 错误并重新启动 DMA 接收，防止串口热插拔导致接收卡死。
3. **初始化 `Shell_Init()`**：
   - `csh_init.sput = csh_sput_cb`（封装 `HAL_UART_Transmit(&huart1, ..., 100)`，后续可升级为 `DMA1_Channel3` 异步发送）；
   - `csh_init.sget = csh_sget_cb`（从 RX 环形缓冲非阻塞读出）；
   - `csh_init.command_table_beg/end` 绑定 `&FSymTab$$Base` / `&FSymTab$$Limit`；
   - `csh_init.variable_table_beg/end` 绑定 `&VSymTab$$Base` / `&VSymTab$$Limit`；
   - `csh_init.user[0] = "root"`、`csh_init.hash[0] = NULL`（免密直进 Shell，免去每次上电输密码）、`csh_init.host = "pres"`；
   - 静态分配 `prompt_buffer[128]`、`history_buffer[256]`、`line_buffer[128]`。
4. **主循环非阻塞调度 `Shell_Process()`**：
   ```c
   void Shell_Process(void)
   {
       chry_shell_task_exec(&s_csh);
       (void)chry_shell_task_repl(&s_csh);
   }
   ```
5. **接入 [Core/Src/main.c](../ProgrammableRES/Core/Src/main.c)**：
   - `USER CODE BEGIN 2`：在 `UI_Init()` 之后调用 `Shell_Init();`
   - `USER CODE BEGIN WHILE`：在 `UI_Process();` 旁调用 `Shell_Process();`

---

## 6. 程控电阻专属命令集规划（`User/shell/shell_cmds.c`）

所有命令统一用 `CSH_CMD_EXPORT_ALIAS_FULL(...)` 注册，并通过 `chry_shell_t *csh = (void *)argv[argc + 1];` 调用 `csh_printf(csh, ...)` 输出：

| 命令 | 用法示例 | 功能说明 | 联动行为 |
| :--- | :--- | :--- | :--- |
| `res` | `res`<br>`res 10000`<br>`res 25.5k` | 无参查询当前阻值/档位/控制字；带参设置目标阻值（自动支持 `100`~`500000` 及 `k`/`K` 后缀） | 调用 `PRes_SetOhm()` + `UI_NotifyResistanceChanged()` 同步屏幕 |
| `step` | `step 1000`<br>`step -500` | 在当前阻值基础上相对增减（自动 100 Ω 对齐与钳位） | 调用 `PRes_StepOhm()` + 刷新屏幕 |
| `relay` | `relay`<br>`relay 0x7FF0`<br>`relay 5 on` | 无参打印 15 路 `RLY1..15` 状态表；支持直接写 15-bit 控制字或单路通断调试 | 调用 `PRes_SetControlWord()` + 刷新屏幕 |
| `save` | `save` | 将当前阻值与配置（带硬件 CRC-16）写入 Flash 末页 | 调用 `AppStorage_Save()` |
| `load` | `load` | 从 Flash 重新加载配置并立即输出 | 调用 `AppStorage_Load()` + `PRes_SetOhm()` + 刷新屏幕 |
| `factory` | `factory` | 恢复出厂默认配置（1.0 kΩ）并写回 Flash | 调用 `AppStorage_GetDefault()` + `AppStorage_Save()` |
| `info` | `info` | 打印系统状态：SYSCLK(168MHz)、Flash DBANK 状态、当前阻值/控制字/吸合数、硬件 CRC16 自测 | 只读查询 |
| `help` / `clear` | `help`<br>`help res`<br>`clear` | CherrySH 内置命令：列出全部命令 / 查看单条帮助 / 清屏 | 内置 |

---

## 7. 资源占用评估（STM32G474CBT6）

| 资源项 | 预估占用 | 芯片总量 | 占比 |
| :--- | :--- | :--- | :--- |
| **Flash (代码 + 只读表)** | ~8 ~ 11 KB（含 readline + help/clear + 业务命令） | 128 KB（可用 124 KB） | ~8% |
| **RAM (静态缓冲 + 结构体)** | ~1.8 KB（RX 512B + history 256B + prompt 128B + line 128B + `chry_shell_t`） | 128 KB | ~1.4% |
| **栈空间 (`StackSize`)** | 已配 8 KB（`0x2000`，CherrySH 峰值仅需 ~2 KB） | 128 KB | 6.25% |
| **堆空间 (`HeapSize`)** | 已配 2 KB（`0x800`） | 128 KB | 1.56% |

---

## 8. 实施步骤与验收清单

### 实施顺序
1. **CubeMX 调整（可选）**：`StackSize = 0x2000` 与 `HeapSize = 0x800` 已就位；若希望串口连续粘贴长命令完全零丢包，可顺手将 `USART1_RX` DMA Mode 从 `Normal` 改为 `Circular` 后重新生成（不改也可用 `ReceiveToIdle_DMA` 或 `Receive_IT` 直接移植）。
2. **拉取裁剪源码**：将 CherrySH 核心文件放入 `Middlewares/CherrySH/`。
3. **编写适配层与命令**：创建 `User/shell/` 下 4 个文件并接入 `main.c`。
4. **配置 Keil**：添加分组、Include 路径，在 Linker `Misc controls` 添加 `--keep=*(FSymTab) --keep=*(VSymTab)`，编译确认 0 error / 0 warning，并在 `.map` 文件中检查 `FSymTab` 与 `VSymTab` 大小非 0。
5. **上电联调验收**（串口终端推荐 **MobaXterm** 或 **TeraTerm**，波特率 `115200 8N1`，流控 `None`）。

### 验收测试用例
- [ ] **提示符显示**：上电按回车出现 `root@pres:/$ ` 提示符，且主界面 EC11 旋钮与 ST7735 刷新保持流畅无卡顿。
- [ ] **命令注册校验**：输入 `help` 能列出 `clear`、`help`、`res`、`step`、`relay`、`save`、`load`、`factory`、`info`（验证 `FSymTab` 未被链接器裁剪且 `PATH` 生效）。
- [ ] **编辑增强测试**：输入 `re` 按 `Tab` 能补全出 `res` / `relay`；按 `↑`/`↓` 可回溯历史命令；按 `←`/`→`、`Backspace` 编辑正常。
- [ ] **硬件与 UI 联动**：执行 `res 25.5k`，实测对应继电器吸合且 ST7735 主界面同步显示 `025.5 kΩ`；执行 `relay` 核对控制字与 [程控电阻板_原理图驱动对照表.html](../ProgrammableRES/Doc/程控电阻板_原理图驱动对照表.html) 一致。
- [ ] **掉电保存测试**：执行 `res 12.3k` → `save` → 断电重启，验证自动恢复 `12.3 kΩ`。

---

## 9. 后续扩展建议（USB 虚拟串口）

当前工程已启用 `USB` 外设（`MX_USB_PCD_Init`），但尚未引入 USB Device CDC 协议栈。CherrySH 底层完全解耦为 `sput` / `sget` 两个回调：
- 后续若接入 **STM32 USB Device CDC** 或同作者的 **CherryUSB（CDC ACM）**，只需把 `csh_sget_cb` / `csh_sput_cb` 绑定到 CDC 的收发环形缓冲，甚至可以实例化两个 `chry_shell_t` 同时支持 **USART1 + USB CDC 双通道控制**，上层 `shell_cmds.c` 无需修改一行代码。
