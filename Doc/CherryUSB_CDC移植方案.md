# CherryUSB 虚拟串口（CDC ACM）移植方案文档（ProgrammableRES / STM32G474CBT6）

> **适用工程**：`ProgrammableRES`（STM32G474CBT6，128 KB Flash / 128 KB RAM，裸机架构）  
> **工具链**：STM32CubeMX 6.18.1 + Keil MDK-ARM（ARM Compiler 6 V6.24，`-O2`）  
> **参考仓库**：[cherry-embedded/CherryUSB](https://github.com/cherry-embedded/CherryUSB)（推荐 v1.4.x / v1.5.x 及以上）  
> **定位说明**：USB CDC 独立作为上位机数据/控制通道（与 USART1 上的 CherrySH 完全隔离，互不干扰；可通过 USART1 Shell 观测 USB 运行状态）

---

## 1. 硬件现状与系统架构

### 1.1 本工程 USB 硬件基础（已核对芯片与代码）

| 项目 | 当前工程实际配置 | 说明 |
| :--- | :--- | :--- |
| **USB IP 类型** | **STM32 FSDEV**（Full-Speed Device，非 OTG/DWC2） | 对应 CherryUSB 的 `port/fsdev/` 驱动，切勿选 `dwc2` |
| **寄存器与 PMA** | `USB_BASE = 0x40005C00UL`<br>`USB_PMAADDR = 0x40006000UL` | 核对 [stm32g4xx_ll_usb.h](../ProgrammableRES/Drivers/STM32G4xx_HAL_Driver/Inc/stm32g4xx_ll_usb.h#L163)：`PMA_ACCESS = 1U`（**极关键，见 3.1 节**） |
| **物理引脚** | `PA11 (USB_DM)`、`PA12 (USB_DP)` | STM32G4 内置 1.5 kΩ D+ 上拉电阻，硬件无需外部上拉 |
| **USB 时钟源** | `HSI48`（48 MHz） | SYSCLK=168 MHz 时 PLLQ 无法分出 48 MHz，**必须开启 CRS 锁相校准（见 3.2 节）** |
| **USB 中断** | `USB_HP_IRQn` + `USB_LP_IRQn`（均已开启） | 全速 CDC 枚举与数据主要走 `USB_LP_IRQn` |
| **Flash / RAM 余量** | ROM 已用 `69.00 KB / 124 KB`（剩余 **55 KB**）<br>RAM 已用 `17.38 KB / 128 KB`（剩余 **110 KB**） | CherryUSB CDC 仅需 ~7~9 KB Flash + ~2 KB RAM，非常充裕 |

### 1.2 三路并行裸机架构

```mermaid
flowchart LR
    Host["PC 上位机软件<br/>(独立业务通道)"] <-->|"USB FS (PA11/PA12)<br/>CDC ACM 虚拟串口"| FSDEV["CherryUSB Core + FSDEV<br/>(USB_LP / USB_HP ISR)"]
    FSDEV -->|"OUT 端点回调"| RXRB["USB RX 环形缓冲 (512B)"]
    TXRB["USB TX 环形缓冲 (1024B)"] -->|"IN 端点 + 自动ZLP"| FSDEV
    RXRB --> APP["User/usb_cdc 通用流接口<br/>UsbCdc_Read / UsbCdc_Write"]
    APP --> TXRB
    APP <-->|"未来业务协议<br/>(如 Modbus/SCPI/二进制帧)"| PRES["User/prog_res<br/>15路程控电阻"]
    UI["User/ui + EC11<br/>(ST7735 中文UI)"] <--> PRES
    SH["User/shell<br/>(USART1 CherrySH)"] <--> PRES
```

---

## 2. 源码裁剪与目录规划（防 CubeMX 误删）

> **重要教训**：本工程 `.ioc` 开启了 `ProjectManager.DeletePrevious=true`，CubeMX 重新生成代码时会清空 `Middlewares/` 目录。**CherryUSB 必须放在 `User/` 目录下**，与 `User/CherrySH/` 并列，彻底免疫 CubeMX 重新生成。

仅提取 CherryUSB Device + FSDEV + CDC ACM 必需文件（约 12 个文件，零 RTOS 依赖）：

```text
ProgrammableRES/
└── User/
    ├── CherryUSB/                       # CherryUSB 精简源码（不受 CubeMX 影响）
    │   ├── common/
    │   │   ├── usb_def.h
    │   │   ├── usb_dcache.h
    │   │   ├── usb_errno.h
    │   │   ├── usb_list.h
    │   │   ├── usb_log.h
    │   │   ├── usb_mem.h
    │   │   ├── usb_osal.h               # 裸机仅声明结构体，不需 osal 实现文件
    │   │   └── usb_util.h
    │   ├── core/
    │   │   ├── usbd_core.h
    │   │   └── usbd_core.c              # USB 设备协议栈核心
    │   ├── class/
    │   │   └── cdc/
    │   │       ├── usb_cdc.h
    │   │       ├── usbd_cdc_acm.h
    │   │       └── usbd_cdc_acm.c       # CDC ACM 虚拟串口类驱动
    │   └── port/
    │       └── fsdev/
    │           ├── usb_fsdev_reg.h
    │           ├── usb_dc_fsdev.c       # STM32 FSDEV 控制器驱动
    │           └── usb_glue_st.c        # (v1.5+ 可选，若自行实现 low_level_init 可不加)
    └── usb_cdc/                         # 本工程移植适配层与业务无关通用流驱动
        ├── usb_config.h                 # CherryUSB 配置文件
        ├── usb_cdc.h                    # 对外流式 API：Init/Process/Read/Write/IsReady
        └── usb_cdc.c                    # 描述符、CRS 时钟校准、端点回调、收发环形缓冲
```

---

## 3. STM32G474 移植必避的 5 个核心坑点

### 3.1 【致命】`CONFIG_USBDEV_FSDEV_PMA_ACCESS` 必须设为 `1`

- 很多网上 STM32F1/F3 的 CherryUSB 教程写的是 `#define CONFIG_USBDEV_FSDEV_PMA_ACCESS 2`，**照抄到 STM32G474 会直接枚举失败**！
- 已核对本工程 ST 官方头文件 [stm32g4xx_ll_usb.h](../ProgrammableRES/Drivers/STM32G4xx_HAL_Driver/Inc/stm32g4xx_ll_usb.h#L163)：
  ```c
  #define PMA_ACCESS 1U
  ```
- STM32G474 的 1024 字节 USB PMA 是连续 16-bit 访问（无 32-bit 步长空洞），因此在 `usb_config.h` 中**必须配置**：
  ```c
  #define CONFIG_USBDEV_FSDEV_PMA_ACCESS 1
  ```

### 3.2 【关键】`HSI48` 必须启用 CRS（时钟恢复系统）

- 当前 [main.c](../ProgrammableRES/Core/Src/main.c#L141-L143) 开启了 `HSI48` 作为 USB 48 MHz 时钟，但尚未开启 **CRS**。
- `HSI48` 裸跑频偏最高可达 ±3%，超过 USB Full-Speed 协议要求的 ±0.25%，在不同 PC 主板/温漂下容易出现“无法识别的 USB 设备”或传输断连。
- 在 `usb_dc_low_level_init()` 中开启 CRS（利用 USB 总线 1 kHz SOF 帧实时自动微调 `HSI48` 到 ±0.11% 以内）：
  ```c
  RCC_CRSInitTypeDef crs_init = { 0 };
  __HAL_RCC_CRS_CLK_ENABLE();
  crs_init.Prescaler             = RCC_CRS_SYNC_DIV1;
  crs_init.Source                = RCC_CRS_SYNC_SOURCE_USB;
  crs_init.Polarity              = RCC_CRS_SYNC_POLARITY_RISING;
  crs_init.ReloadValue           = __HAL_RCC_CRS_RELOADVALUE_CALCULATE(48000000U, 1000U);
  crs_init.ErrorLimitValue       = RCC_CRS_ERRORLIMIT_DEFAULT;
  crs_init.HSI48CalibrationValue = RCC_CRS_HSI48CALIBRATION_DEFAULT;
  HAL_RCCEx_CRSConfig(&crs_init);
  ```

### 3.3 【关键】接管中断与避免和 `HAL_PCD` 冲突

CherryUSB 直接操作 `USB` 寄存器，**不能**与 ST 的 `HAL_PCD_Init` / `HAL_PCD_IRQHandler` 同时工作。推荐采用**兼容 CubeMX 重新生成**的接管方式：

1. **中断接管（修改 [stm32g4xx_it.c](../ProgrammableRES/Core/Src/stm32g4xx_it.c#L296-L318) 的 `USER CODE` 区）**：
   ```c
   /* USER CODE BEGIN Includes */
   extern void USBD_IRQHandler(uint8_t busid);
   /* USER CODE END Includes */

   void USB_HP_IRQHandler(void)
   {
     /* USER CODE BEGIN USB_HP_IRQn 0 */
     USBD_IRQHandler(0);
     return;
     /* USER CODE END USB_HP_IRQn 0 */
     HAL_PCD_IRQHandler(&hpcd_USB_FS);
   }

   void USB_LP_IRQHandler(void)
   {
     /* USER CODE BEGIN USB_LP_IRQn 0 */
     USBD_IRQHandler(0);
     return;
     /* USER CODE END USB_LP_IRQn 0 */
     HAL_PCD_IRQHandler(&hpcd_USB_FS);
   }
   ```
   > 放在 `USER CODE BEGIN ... 0` 并直接 `return;`，后续不管 CubeMX 重新生成多少次，都不会再误调 `HAL_PCD_IRQHandler`。
2. **初始化去重（两种方式二选一）**：
   - **方式 A（推荐，最干净）**：在 CubeMX `Project Manager -> Advanced Settings` 中取消勾选 `MX_USB_PCD_Init` 的 **Generate Function Call**（但保持 USB 外设勾选为 `Device_FS`，让 CubeMX 继续保留 `PA11/PA12` 引脚与 `USB_HP/LP` 中断向量）；
   - **方式 B（不改 CubeMX）**：在 `UsbCdc_Init()` 开头调用 `HAL_PCD_DeInit(&hpcd_USB_FS);`，清掉 HAL PCD 状态后由 `usb_dc_low_level_init()` 重新开时钟、CRS、NVIC，再调用 `usbd_initialize()`。

### 3.4 【关键】Bulk IN 传输的 64 字节 ZLP 与未连接防卡死

- **ZLP（Zero-Length Packet）**：Full-Speed Bulk 端点最大包长 `MPS = 64`。如果一次发送的总字节数恰好是 `64` 的整数倍（例如 `64`、`128` 字节），驱动必须在最后一包发完后再调用一次 `usbd_ep_start_write(0, CDC_IN_EP, NULL, 0)` 发送 0 字节包，告知 Windows/Linux CDC 驱动本次传输结束。
- **DTR / 枚举状态门控**：
  - 仅在收到 `USBD_EVENT_CONFIGURED` 后才允许提交 `usbd_ep_start_read()` 和发送数据；
  - 收到 `USBD_EVENT_RESET` / `USBD_EVENT_DISCONNECTED` 时，立即复位 `tx_busy = 0`、`configured = 0`、`dtr_active = 0`，避免拔线重插后发送状态机永久死锁；
  - 当上位机未打开串口（`dtr_active == 0`）时，可配置策略为直接丢弃并计入 `tx_dropped`（或仅缓存不阻塞主循环），确保拔掉 USB 线时程控电阻面板、EC11 与 USART1 Shell 照常流畅运行。

### 3.5 【工程】Keil AC6 选项与 `.sct` 提醒

- **对齐宏**：STM32G474 FSDEV 不使用 DMA 访问系统 RAM，无 D-Cache，不需要特殊内存段对齐，但仍按 CherryUSB 规范对端点收发缓冲加 `USB_NOCACHE_RAM_SECTION USB_MEM_ALIGNX`（默认 4 字节对齐）。
- **日志输出重定向**：将 `CONFIG_USB_PRINTF` 绑定到空宏（发布期）或 `Shell_Printf`（仅用于非 ISR 调试期，**注意不要在 USB 中断内调带格式化的大开销打印**，建议 `CONFIG_USB_DBG_LEVEL = USB_DBG_ERROR` 或 `USB_DBG_WARNING`）。
- **自定义 `.sct`**：每次 CubeMX 重新生成后，确认 Keil 的 `Scatter File` 仍指向 [ProgrammableRES_custom.sct](../ProgrammableRES/MDK-ARM/ProgrammableRES_custom.sct)。

---

## 4. `usb_config.h` 推荐配置

创建 `User/usb_cdc/usb_config.h`（适配 CherryUSB v1.4/v1.5+）：

```c
#ifndef CHERRYUSB_CONFIG_H
#define CHERRYUSB_CONFIG_H

/* 日志等级：调试枚举阶段可临时改为 USB_DBG_INFO，正常使用建议 USB_DBG_ERROR */
#define CONFIG_USB_DBG_LEVEL            USB_DBG_ERROR
#define CONFIG_USB_PRINTF(...)          ((void)0)

/* 内存对齐与裸机无缓存配置 */
#ifndef USB_NOCACHE_RAM_SECTION
#define USB_NOCACHE_RAM_SECTION
#endif
#ifndef CONFIG_USB_ALIGN_SIZE
#define CONFIG_USB_ALIGN_SIZE           4
#endif

/* ---------------- USB Device 核心配置 ---------------- */
#define CONFIG_USBDEV_MAX_BUS           1
#define CONFIG_USBDEV_EP_NUM            4       /* EP0 + CDC_IN + CDC_OUT + CDC_INT */
#define CONFIG_USBDEV_ADVANCE_DESC      1       /* 使用新版 struct usb_descriptor 回调模式 */
#define CONFIG_USBDEV_REQUEST_BUFFER_LEN 256

/* ---------------- STM32G474 FSDEV 专用配置 ---------------- */
#define CONFIG_USBDEV_FSDEV_PMA_ACCESS  1       /* 核对 stm32g4xx_ll_usb.h: PMA_ACCESS = 1U */

#endif /* CHERRYUSB_CONFIG_H */
```

---

## 5. `User/usb_cdc/` 驱动接口与实现设计

### 5.1 端点与描述符规划

- **VID / PID**：调试期可用 CherryUSB 默认 `0xFFFF / 0xFFFF`（或自定义内部测试 ID），厂商/产品字符串设为 `"ProgrammableRES"` / `"ProgrammableRES CDC"`，序列号可从 STM32G4 96-bit 唯一 ID（`UID_BASE = 0x1FFF7590UL`）动态生成，保证多块板子同时插电脑不冲突。
- **端点分配**（STM32G474 共 8 个双向端点，1024 B PMA）：
  - `EP0 (0x00 / 0x80)`：Control，MPS = 64 B
  - `CDC_OUT_EP = 0x01`：Bulk OUT，MPS = 64 B
  - `CDC_IN_EP  = 0x81`：Bulk IN，MPS = 64 B
  - `CDC_INT_EP = 0x82`：Interrupt IN，MPS = 16 B（用于通知类状态）
  - 总 PMA 占用：`64(BTABLE) + 64 + 64 + 64 + 64 + 16 = 336 B << 1024 B`，非常充裕。

### 5.2 底层初始化回调 `usb_dc_low_level_init(uint8_t busid)`

在 `User/usb_cdc/usb_cdc.c` 中实现（若不引入 `usb_glue_st.c`）：
1. 选择 `USB` 时钟源为 `RCC_USBCLKSOURCE_HSI48` 并开启 `__HAL_RCC_USB_CLK_ENABLE()`；
2. 开启 **CRS** 并锁相到 `RCC_CRS_SYNC_SOURCE_USB`；
3. 开启 `USB_HP_IRQn`（优先级 `1, 0`）和 `USB_LP_IRQn`（优先级 `1, 0`）；
4. 如需兼容默认未关 `MX_USB_PCD_Init()`，此前先 `HAL_PCD_DeInit(&hpcd_USB_FS)`。

### 5.3 对外业务无关流式 API（`User/usb_cdc/usb_cdc.h`）

```c
#ifndef USB_CDC_H
#define USB_CDC_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef struct {
    uint32_t baudrate;
    uint8_t  stop_bits;    /* 0:1bit, 1:1.5bit, 2:2bit */
    uint8_t  parity;       /* 0:None, 1:Odd, 2:Even */
    uint8_t  data_bits;    /* 8 */
} UsbCdc_LineCoding_t;

typedef struct {
    bool     configured;   /* USB 枚举完成 */
    bool     dtr_active;   /* 上位机已打开虚拟串口 */
    uint32_t rx_bytes;
    uint32_t tx_bytes;
    uint32_t rx_dropped;
    uint32_t tx_dropped;
} UsbCdc_Stats_t;

void     UsbCdc_Init(void);
void     UsbCdc_Process(void);
bool     UsbCdc_IsReady(void);          /* configured && dtr_active */
uint16_t UsbCdc_Available(void);        /* RX 环形缓冲可读字节数 */
uint16_t UsbCdc_Read(uint8_t *buf, uint16_t max_len);
uint16_t UsbCdc_Write(const uint8_t *buf, uint16_t len);
void     UsbCdc_GetLineCoding(UsbCdc_LineCoding_t *coding);
void     UsbCdc_GetStats(UsbCdc_Stats_t *stats);

#ifdef __cplusplus
}
#endif

#endif /* USB_CDC_H */
```

### 5.4 收发数据流细节

- **接收路径（零拷贝式快速转存）**：
  1. 枚举完成回调（`USBD_EVENT_CONFIGURED`）立即提交 `usbd_ep_start_read(0, CDC_OUT_EP, s_ep_out_buf, 64)`；
  2. `usbd_cdc_acm_bulk_out(busid, ep, nbytes)` 中将 `s_ep_out_buf[0..nbytes)` 写入 512 B RX 环形缓冲（满则计入 `rx_dropped`），并立即再次调用 `usbd_ep_start_read()` 准备下一包；
  3. 业务层在主循环通过 `UsbCdc_Available()` / `UsbCdc_Read()` 消费数据。
- **发送路径（1024 B TX 环形缓冲 + 64 B 分包 + ZLP）**：
  1. 业务层调 `UsbCdc_Write()` 写入 TX 环形缓冲，立即尝试触发首包发送；
  2. `usb_cdc_tx_kick()` 将最多 64 B 拷贝到 `s_ep_in_buf[64]`，置 `s_tx_busy = 1`，记录 `s_last_tx_len = chunk`，调 `usbd_ep_start_write(0, CDC_IN_EP, s_ep_in_buf, chunk)`；
  3. `usbd_cdc_acm_bulk_in()` 完成回调中：
     - 若 TX 缓冲还有数据，继续发下一包；
     - 若 TX 缓冲已空且 `s_last_tx_len == 64`，补发一包 ZLP（`usbd_ep_start_write(0, CDC_IN_EP, NULL, 0)`，`s_last_tx_len = 0`）；
     - 否则清 `s_tx_busy = 0`。

### 5.5 接入 [Core/Src/main.c](../ProgrammableRES/Core/Src/main.c)

```c
/* USER CODE BEGIN Includes */
#include "ec11.h"
#include "ui.h"
#include "shell_port.h"
#include "usb_cdc.h"
/* USER CODE END Includes */

/* USER CODE BEGIN 2 */
UI_Init();
HAL_TIM_Base_Start_IT(&htim17);
if (Shell_Init() != 0)
{
  Error_Handler();
}
UsbCdc_Init();
/* USER CODE END 2 */

/* USER CODE BEGIN WHILE */
while (1)
{
  UI_Process();
  Shell_Process();
  UsbCdc_Process();
  /* USER CODE END WHILE */
}
```

---

## 6. Keil 工程配置清单

在 [MDK-ARM/ProgrammableRES.uvprojx](../ProgrammableRES/MDK-ARM/ProgrammableRES.uvprojx) 中添加：

1. **Include Paths** 新增 4 条：
   - `../User/CherryUSB/common`
   - `../User/CherryUSB/core`
   - `../User/CherryUSB/class/cdc`
   - `../User/usb_cdc`
2. **Source Groups** 新增 2 个分组：
   - `User/CherryUSB`：`usbd_core.c`、`usbd_cdc_acm.c`、`usb_dc_fsdev.c`
   - `User/USB_CDC`：`usb_cdc.c`
3. **预留可选调试联动**：在 [User/shell/shell_cmds.c](../ProgrammableRES/User/shell/shell_cmds.c) 的 `info` 命令中附加打印 `UsbCdc_GetStats()`，无需拔插调试器即可在 USART1 串口实时查看 USB 枚举、DTR 与收发计数。

---

## 7. 资源占用预估（叠加当前工程）

| 资源 | 当前已用（`-O2`） | CherryUSB CDC 增量 | 合计占用 | 剩余空间 |
| :--- | :--- | :--- | :--- | :--- |
| **Flash (ROM)** | `69.00 KB` | `+7 ~ 9 KB` | **~77 KB / 124 KB** | **~47 KB** |
| **RAM** | `17.38 KB` | `+2.0 KB`（512B RX + 1KB TX + 描述符/状态） | **~19.4 KB / 128 KB** | **~108.6 KB** |

---

## 8. 实施步骤与验收清单

### 实施顺序
1. 拉取 CherryUSB 源码，按第 2 节精简拷贝至 `User/CherryUSB/`（不要放 `Middlewares/`）。
2. 新建 `User/usb_cdc/usb_config.h`、`usb_cdc.h`、`usb_cdc.c`，确保 `CONFIG_USBDEV_FSDEV_PMA_ACCESS = 1` 且已开启 CRS。
3. 在 [stm32g4xx_it.c](../ProgrammableRES/Core/Src/stm32g4xx_it.c) 的 `USER CODE` 区接管 `USB_HP_IRQHandler` / `USB_LP_IRQHandler`，并在 [main.c](../ProgrammableRES/Core/Src/main.c) 接入 `UsbCdc_Init()` / `UsbCdc_Process()`。
4. 在 Keil 添加分组与头文件路径，确认 `Scatter File` 为 [ProgrammableRES_custom.sct](../ProgrammableRES/MDK-ARM/ProgrammableRES_custom.sct)，全量编译 0 Error / 0 Warning。
5. 编写临时回环测试（收到啥回啥）验收通过后，再挂载你的 USB 业务协议。

### 验收测试用例
- [ ] **免驱枚举**：插上 PC（Windows 10/11 / Linux），设备管理器直接识别出 `USB 串行设备 (COMx)`，无黄色感叹号，且设备信息显示自定义产品名与唯一序列号。
- [ ] **64 字节边界（ZLP 验证）**：分别向虚拟串口发送 `1 B`、`63 B`、`64 B`、`65 B`、`128 B`、`256 B` 数据，回环均瞬间完整返回，无 64 B 卡包/粘包现象。
- [ ] **热插拔与未打开串口鲁棒性**：拔掉 USB 线或关闭 PC 端串口工具时，设备调用 `UsbCdc_Write()` 不阻塞、不死机，EC11 旋钮、ST7735 画面与 USART1 CherrySH 均保持 100% 流畅；重新插回可自动重新枚举通信。
- [ ] **长时间压力测试**：以高频连续收发（例如每 10 ms 收发 128 B 持续 5 分钟），核对 `rx_dropped == 0`、`tx_dropped == 0` 且无掉线（验证 CRS 时钟校准稳定）。
- [ ] **多通道并发验证**：USB 持续收发期间，同时旋转 EC11 调节阻值并在 USART1 CherrySH 执行 `info` / `res 10k` / `save`，三路互不干扰、不卡顿。
