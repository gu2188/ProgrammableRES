#ifndef CHERRYUSB_CONFIG_H
#define CHERRYUSB_CONFIG_H

/* 日志配置：默认仅保留错误级并屏蔽打印，避免在 USB 中断中阻塞 */
#define CONFIG_USB_DBG_LEVEL             USB_DBG_ERROR
#define CONFIG_USB_PRINTF(...)           ((void)0)

/* STM32G474 无 D-Cache，FSDEV 通过 PMA 读写，不需要特殊内存段 */
#ifndef USB_NOCACHE_RAM_SECTION
#define USB_NOCACHE_RAM_SECTION
#endif
#ifndef CONFIG_USB_ALIGN_SIZE
#define CONFIG_USB_ALIGN_SIZE            4
#endif

/* ================ USB Device Stack Configuration ================ */
#define CONFIG_USBDEV_MAX_BUS            1
#define CONFIG_USBDEV_EP_NUM             8
#define CONFIG_USBDEV_ADVANCE_DESC
#define CONFIG_USBDEV_REQUEST_BUFFER_LEN 256

/* ================ STM32G474 FSDEV Configuration ================ */
/* 核对 Drivers/STM32G4xx_HAL_Driver/Inc/stm32g4xx_ll_usb.h: PMA_ACCESS = 1U */
#define CONFIG_USBDEV_FSDEV_PMA_ACCESS   1
#define CONFIG_USB_FSDEV_RAM_SIZE        1024

#endif /* CHERRYUSB_CONFIG_H */
