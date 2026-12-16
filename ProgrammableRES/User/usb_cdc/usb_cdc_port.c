/**
 * @file    usb_cdc_port.c
 * @brief   CherryUSB CDC ACM 设备描述符、端点中断与无阻塞环形缓冲实现
 */
#include "usb_cdc_port.h"
#include "main.h"
#include "usb.h"
#include "usbd_core.h"
#include "usbd_cdc_acm.h"
#include <stdio.h>
#include <string.h>

/* ==========================================================================
 * 端点与描述符参数 (STM32G474 FSDEV Full-Speed, MPS = 64B)
 * ========================================================================== */
#define USB_CDC_BUS_ID       0U
#define CDC_IN_EP            0x81U
#define CDC_OUT_EP           0x02U
#define CDC_INT_EP           0x83U
#define CDC_MAX_MPS          64U

#define USBD_VID             0xFFFFU
#define USBD_PID             0x4741U
#define USBD_MAX_POWER       100U
#define USB_CONFIG_SIZE      (9U + CDC_ACM_DESCRIPTOR_LEN)

#define USB_CDC_RX_RING_SIZE 512U
#define USB_CDC_RX_RING_MASK (USB_CDC_RX_RING_SIZE - 1U)
#define USB_CDC_TX_RING_SIZE 1024U
#define USB_CDC_TX_RING_MASK (USB_CDC_TX_RING_SIZE - 1U)

/* ==========================================================================
 * USB 描述符定义 (CONFIG_USBDEV_ADVANCE_DESC)
 * ========================================================================== */
static const uint8_t s_device_descriptor[] = {
    USB_DEVICE_DESCRIPTOR_INIT(USB_2_0, 0xEF, 0x02, 0x01, USBD_VID, USBD_PID, 0x0100, 0x01)
};

static const uint8_t s_config_descriptor_fs[] = {
    USB_CONFIG_DESCRIPTOR_INIT(USB_CONFIG_SIZE, 0x02, 0x01, USB_CONFIG_BUS_POWERED, USBD_MAX_POWER),
    CDC_ACM_DESCRIPTOR_INIT(0x00, CDC_INT_EP, CDC_OUT_EP, CDC_IN_EP, USB_BULK_EP_MPS_FS, 0x02)
};

static const uint8_t s_device_quality_descriptor[] = {
    USB_DEVICE_QUALIFIER_DESCRIPTOR_INIT(USB_2_0, 0xEF, 0x02, 0x01, 0x01),
};

static const uint8_t s_other_speed_config_descriptor_fs[] = {
    USB_OTHER_SPEED_CONFIG_DESCRIPTOR_INIT(USB_CONFIG_SIZE, 0x02, 0x01, USB_CONFIG_BUS_POWERED, USBD_MAX_POWER),
    CDC_ACM_DESCRIPTOR_INIT(0x00, CDC_INT_EP, CDC_OUT_EP, CDC_IN_EP, USB_BULK_EP_MPS_FS, 0x02)
};

static char s_serial_number[25] = "000000000000000000000000";

static const char *s_string_descriptors[] = {
    (const char[]){ 0x09, 0x04 }, /* LangID: English (US) */
    "ProgrammableRES",            /* Manufacturer */
    "ProgrammableRES USB CDC",    /* Product */
    s_serial_number               /* Serial Number (from STM32G4 96-bit UID) */
};

static const uint8_t *usb_device_descriptor_cb(uint8_t speed)
{
    (void)speed;
    return s_device_descriptor;
}

static const uint8_t *usb_config_descriptor_cb(uint8_t speed)
{
    (void)speed;
    return s_config_descriptor_fs;
}

static const uint8_t *usb_device_quality_descriptor_cb(uint8_t speed)
{
    (void)speed;
    return s_device_quality_descriptor;
}

static const uint8_t *usb_other_speed_descriptor_cb(uint8_t speed)
{
    (void)speed;
    return s_other_speed_config_descriptor_fs;
}

static const char *usb_string_descriptor_cb(uint8_t speed, uint8_t index)
{
    (void)speed;
    if (index >= (sizeof(s_string_descriptors) / sizeof(s_string_descriptors[0]))) {
        return NULL;
    }
    return s_string_descriptors[index];
}

static const struct usb_descriptor s_cdc_descriptor = {
    .device_descriptor_callback         = usb_device_descriptor_cb,
    .config_descriptor_callback         = usb_config_descriptor_cb,
    .device_quality_descriptor_callback = usb_device_quality_descriptor_cb,
    .other_speed_descriptor_callback    = usb_other_speed_descriptor_cb,
    .string_descriptor_callback         = usb_string_descriptor_cb
};

/* ==========================================================================
 * 端点缓冲、环形队列与运行状态
 * ========================================================================== */
static USB_NOCACHE_RAM_SECTION USB_MEM_ALIGNX uint8_t s_ep_out_buf[CDC_MAX_MPS];
static USB_NOCACHE_RAM_SECTION USB_MEM_ALIGNX uint8_t s_ep_in_buf[CDC_MAX_MPS];

static uint8_t s_rx_ring[USB_CDC_RX_RING_SIZE];
static volatile uint16_t s_rx_head = 0U;
static volatile uint16_t s_rx_tail = 0U;

static uint8_t s_tx_ring[USB_CDC_TX_RING_SIZE];
static volatile uint16_t s_tx_head = 0U;
static volatile uint16_t s_tx_tail = 0U;

static volatile bool s_configured   = false;
static volatile bool s_dtr_active   = false;
static volatile bool s_host_active  = false;
static volatile bool s_tx_busy      = false;
static volatile bool s_tx_need_zlp  = false;
static bool          s_initialized  = false;

static volatile uint32_t s_rx_bytes   = 0U;
static volatile uint32_t s_tx_bytes   = 0U;
static volatile uint32_t s_rx_dropped = 0U;
static volatile uint32_t s_tx_dropped = 0U;

static struct cdc_line_coding s_line_coding = {
    .dwDTERate   = 115200U,
    .bCharFormat = 0U,
    .bParityType = 0U,
    .bDataBits   = 8U
};

static struct usbd_interface s_intf0;
static struct usbd_interface s_intf1;

/* ==========================================================================
 * STM32G474 底层硬件初始化 (供 usb_dc_fsdev.c 调用)
 * ========================================================================== */
void usb_dc_low_level_init(uint8_t busid)
{
    RCC_PeriphCLKInitTypeDef periph_clk = { 0 };
    RCC_CRSInitTypeDef crs_init = { 0 };
    (void)busid;

    /* 1. 选择 HSI48 (48 MHz) 作为 USB 时钟并使能 USB 外设时钟 */
    periph_clk.PeriphClockSelection = RCC_PERIPHCLK_USB;
    periph_clk.UsbClockSelection    = RCC_USBCLKSOURCE_HSI48;
    if (HAL_RCCEx_PeriphCLKConfig(&periph_clk) != HAL_OK) {
        Error_Handler();
    }
    __HAL_RCC_USB_CLK_ENABLE();

    /* 2. 开启 CRS 时钟恢复系统，通过 USB SOF (1 kHz) 自动校准 HSI48 */
    __HAL_RCC_CRS_CLK_ENABLE();
    crs_init.Prescaler             = RCC_CRS_SYNC_DIV1;
    crs_init.Source                = RCC_CRS_SYNC_SOURCE_USB;
    crs_init.Polarity              = RCC_CRS_SYNC_POLARITY_RISING;
    crs_init.ReloadValue           = __HAL_RCC_CRS_RELOADVALUE_CALCULATE(48000000U, 1000U);
    crs_init.ErrorLimitValue       = RCC_CRS_ERRORLIMIT_DEFAULT;
    crs_init.HSI48CalibrationValue = RCC_CRS_HSI48CALIBRATION_DEFAULT;
    HAL_RCCEx_CRSConfig(&crs_init);

    /* 3. 配置并使能 USB 高/低优先级中断 */
    HAL_NVIC_SetPriority(USB_HP_IRQn, 1U, 0U);
    HAL_NVIC_EnableIRQ(USB_HP_IRQn);
    HAL_NVIC_SetPriority(USB_LP_IRQn, 1U, 0U);
    HAL_NVIC_EnableIRQ(USB_LP_IRQn);
}

void usb_dc_low_level_deinit(uint8_t busid)
{
    (void)busid;
    HAL_NVIC_DisableIRQ(USB_HP_IRQn);
    HAL_NVIC_DisableIRQ(USB_LP_IRQn);
    __HAL_RCC_USB_CLK_DISABLE();
    __HAL_RCC_CRS_CLK_DISABLE();
}

/* ==========================================================================
 * 发送调度核心 (支持主循环与 ISR 安全调用，自动 64B 分包 + ZLP)
 * ========================================================================== */
static void usb_cdc_tx_kick_locked(void)
{
    uint16_t head;
    uint16_t tail;
    uint16_t chunk = 0U;

    if (!s_configured || s_tx_busy) {
        return;
    }

    head = s_tx_head;
    tail = s_tx_tail;
    if (head == tail) {
        return;
    }

    while ((tail != head) && (chunk < CDC_MAX_MPS)) {
        s_ep_in_buf[chunk++] = s_tx_ring[tail];
        tail = (uint16_t)((tail + 1U) & USB_CDC_TX_RING_MASK);
    }

    s_tx_tail     = tail;
    s_tx_busy     = true;
    s_tx_need_zlp = ((chunk == CDC_MAX_MPS) && (tail == head));
    s_tx_bytes   += chunk;

    if (usbd_ep_start_write(USB_CDC_BUS_ID, CDC_IN_EP, s_ep_in_buf, chunk) != 0) {
        s_tx_busy     = false;
        s_tx_need_zlp = false;
        s_tx_dropped += chunk;
    }
}

static void usb_cdc_tx_kick(void)
{
    uint32_t primask = __get_PRIMASK();
    __disable_irq();
    usb_cdc_tx_kick_locked();
    if (primask == 0U) {
        __enable_irq();
    }
}

/* ==========================================================================
 * CherryUSB 事件与端点回调 (ISR 上下文)
 * ========================================================================== */
static void usbd_event_handler(uint8_t busid, uint8_t event)
{
    switch (event) {
    case USBD_EVENT_RESET:
    case USBD_EVENT_DISCONNECTED:
        s_configured  = false;
        s_dtr_active  = false;
        s_host_active = false;
        s_tx_busy     = false;
        s_tx_need_zlp = false;
        s_tx_tail     = s_tx_head;
        break;

    case USBD_EVENT_CONFIGURED:
        s_configured  = true;
        s_tx_busy     = false;
        s_tx_need_zlp = false;
        (void)usbd_ep_start_read(busid, CDC_OUT_EP, s_ep_out_buf, CDC_MAX_MPS);
        break;

    case USBD_EVENT_CONNECTED:
    case USBD_EVENT_RESUME:
    case USBD_EVENT_SUSPEND:
    case USBD_EVENT_SET_REMOTE_WAKEUP:
    case USBD_EVENT_CLR_REMOTE_WAKEUP:
    default:
        break;
    }
}

static void usbd_cdc_acm_bulk_out(uint8_t busid, uint8_t ep, uint32_t nbytes)
{
    (void)ep;
    uint16_t head = s_rx_head;
    uint16_t tail = s_rx_tail;

    for (uint32_t i = 0U; i < nbytes; ++i) {
        uint16_t next = (uint16_t)((head + 1U) & USB_CDC_RX_RING_MASK);
        if (next == tail) {
            s_rx_dropped += (nbytes - i);
            break;
        }
        s_rx_ring[head] = s_ep_out_buf[i];
        head = next;
        ++s_rx_bytes;
    }
    s_rx_head = head;
    if (nbytes > 0U) {
        s_host_active = true;
    }

    /* 立即提交下一次 OUT 接收 */
    (void)usbd_ep_start_read(busid, CDC_OUT_EP, s_ep_out_buf, CDC_MAX_MPS);
}

static void usbd_cdc_acm_bulk_in(uint8_t busid, uint8_t ep, uint32_t nbytes)
{
    (void)ep;
    (void)nbytes;

    if (!s_configured) {
        s_tx_busy     = false;
        s_tx_need_zlp = false;
        return;
    }

    if (s_tx_head != s_tx_tail) {
        s_tx_busy = false;
        usb_cdc_tx_kick_locked();
    } else if (s_tx_need_zlp) {
        s_tx_need_zlp = false;
        if (usbd_ep_start_write(busid, CDC_IN_EP, NULL, 0U) != 0) {
            s_tx_busy = false;
        }
    } else {
        s_tx_busy = false;
    }
}

static struct usbd_endpoint s_cdc_out_ep = {
    .ep_addr = CDC_OUT_EP,
    .ep_cb   = usbd_cdc_acm_bulk_out
};

static struct usbd_endpoint s_cdc_in_ep = {
    .ep_addr = CDC_IN_EP,
    .ep_cb   = usbd_cdc_acm_bulk_in
};

/* CDC 类控制请求回调 (覆盖 usbd_cdc_acm.c 中的弱定义) */
void usbd_cdc_acm_set_line_coding(uint8_t busid, uint8_t intf, struct cdc_line_coding *line_coding)
{
    (void)busid;
    (void)intf;
    if (line_coding != NULL) {
        s_line_coding = *line_coding;
    }
}

void usbd_cdc_acm_get_line_coding(uint8_t busid, uint8_t intf, struct cdc_line_coding *line_coding)
{
    (void)busid;
    (void)intf;
    if (line_coding != NULL) {
        *line_coding = s_line_coding;
    }
}

void usbd_cdc_acm_set_dtr(uint8_t busid, uint8_t intf, bool dtr)
{
    (void)busid;
    (void)intf;
    s_dtr_active = dtr;
    if (!dtr) {
        s_host_active = false;
    }
}

void usbd_cdc_acm_set_rts(uint8_t busid, uint8_t intf, bool rts)
{
    (void)busid;
    (void)intf;
    (void)rts;
}

/* ==========================================================================
 * 对外公共 API
 * ========================================================================== */
void UsbCdc_Init(void)
{
    if (s_initialized) {
        return;
    }

    /* 释放 CubeMX MX_USB_PCD_Init() 可能初始化的 HAL PCD，由 CherryUSB 独占接管 */
    if (hpcd_USB_FS.Instance == USB) {
        (void)HAL_PCD_DeInit(&hpcd_USB_FS);
    }

    /* 使用 STM32G474 96-bit 唯一 ID 生成设备序列号 */
    (void)snprintf(s_serial_number, sizeof(s_serial_number), "%08lX%08lX%08lX",
                   (unsigned long)HAL_GetUIDw0(),
                   (unsigned long)HAL_GetUIDw1(),
                   (unsigned long)HAL_GetUIDw2());

    s_rx_head     = 0U;
    s_rx_tail     = 0U;
    s_tx_head     = 0U;
    s_tx_tail     = 0U;
    s_configured  = false;
    s_dtr_active  = false;
    s_host_active = false;
    s_tx_busy     = false;
    s_tx_need_zlp = false;

    usbd_desc_register(USB_CDC_BUS_ID, &s_cdc_descriptor);
    usbd_add_interface(USB_CDC_BUS_ID, usbd_cdc_acm_init_intf(USB_CDC_BUS_ID, &s_intf0));
    usbd_add_interface(USB_CDC_BUS_ID, usbd_cdc_acm_init_intf(USB_CDC_BUS_ID, &s_intf1));
    usbd_add_endpoint(USB_CDC_BUS_ID, &s_cdc_out_ep);
    usbd_add_endpoint(USB_CDC_BUS_ID, &s_cdc_in_ep);

    (void)usbd_initialize(USB_CDC_BUS_ID, USB_BASE, usbd_event_handler);
    s_initialized = true;
}

void UsbCdc_Process(void)
{
    if (!s_initialized) {
        return;
    }
    usb_cdc_tx_kick();
}

bool UsbCdc_IsReady(void)
{
    return (s_configured && (s_dtr_active || s_host_active));
}

bool UsbCdc_IsConfigured(void)
{
    return s_configured;
}

uint16_t UsbCdc_Available(void)
{
    return (uint16_t)((s_rx_head - s_rx_tail) & USB_CDC_RX_RING_MASK);
}

uint16_t UsbCdc_Read(uint8_t *buf, uint16_t max_len)
{
    uint16_t count = 0U;
    uint16_t tail;

    if ((buf == NULL) || (max_len == 0U)) {
        return 0U;
    }

    tail = s_rx_tail;
    while ((count < max_len) && (tail != s_rx_head)) {
        buf[count++] = s_rx_ring[tail];
        tail = (uint16_t)((tail + 1U) & USB_CDC_RX_RING_MASK);
    }
    s_rx_tail = tail;
    return count;
}

uint16_t UsbCdc_Write(const uint8_t *buf, uint16_t len)
{
    uint16_t head;
    uint16_t tail;
    uint16_t pending;
    uint16_t available;
    uint16_t count;

    if ((buf == NULL) || (len == 0U)) {
        return 0U;
    }

    if (!s_configured || (!s_dtr_active && !s_host_active)) {
        s_tx_dropped += len;
        return 0U;
    }

    uint32_t primask = __get_PRIMASK();
    __disable_irq();

    head      = s_tx_head;
    tail      = s_tx_tail;
    pending   = (uint16_t)((head - tail) & USB_CDC_TX_RING_MASK);
    available = (uint16_t)(USB_CDC_TX_RING_MASK - pending);
    count     = (len < available) ? len : available;

    for (uint16_t i = 0U; i < count; ++i) {
        s_tx_ring[head] = buf[i];
        head = (uint16_t)((head + 1U) & USB_CDC_TX_RING_MASK);
    }
    s_tx_head = head;
    s_tx_dropped += (uint32_t)(len - count);

    usb_cdc_tx_kick_locked();

    if (primask == 0U) {
        __enable_irq();
    }

    return count;
}

void UsbCdc_GetLineCoding(UsbCdc_LineCoding_t *coding)
{
    if (coding == NULL) {
        return;
    }
    uint32_t primask = __get_PRIMASK();
    __disable_irq();
    coding->baudrate  = s_line_coding.dwDTERate;
    coding->stop_bits = s_line_coding.bCharFormat;
    coding->parity    = s_line_coding.bParityType;
    coding->data_bits = s_line_coding.bDataBits;
    if (primask == 0U) {
        __enable_irq();
    }
}

void UsbCdc_GetStats(UsbCdc_Stats_t *stats)
{
    if (stats == NULL) {
        return;
    }
    uint32_t primask = __get_PRIMASK();
    __disable_irq();
    stats->configured = s_configured;
    stats->dtr_active = s_dtr_active;
    stats->rx_bytes   = s_rx_bytes;
    stats->tx_bytes   = s_tx_bytes;
    stats->rx_dropped = s_rx_dropped;
    stats->tx_dropped = s_tx_dropped;
    if (primask == 0U) {
        __enable_irq();
    }
}
