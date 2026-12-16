/**
 * @file    usb_proto.h
 * @brief   上位机二进制通信协议栈接口（帧头 0xAA 0x55 + 硬件 CRC16-MODBUS + 事件主动推送）
 */
#ifndef USB_PROTO_H
#define USB_PROTO_H

#include <stdbool.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/* ==========================================================================
 * ProgrammableRES 上位机通信协议 (V1.0)
 * 帧格式: AA 55 | VER(1) | SEQ(1) | TYPE(1) | CMD(1) | LEN(2 LE) | PAYLOAD | CRC16(2 LE)
 * ========================================================================== */
#define USB_PROTO_SOF0               0xAAU
#define USB_PROTO_SOF1               0x55U
#define USB_PROTO_VER                0x01U
#define USB_PROTO_MAX_PAYLOAD        240U
#define USB_PROTO_FRAME_TIMEOUT_MS   50U

/* 帧类型 */
#define USB_PROTO_TYPE_REQ           0x01U
#define USB_PROTO_TYPE_RESP          0x02U
#define USB_PROTO_TYPE_EVENT         0x03U

/* 应答状态码 */
#define USB_PROTO_OK                 0x00U
#define USB_PROTO_ERR_CRC            0x01U
#define USB_PROTO_ERR_UNKNOWN_CMD    0x02U
#define USB_PROTO_ERR_BAD_LEN        0x03U
#define USB_PROTO_ERR_PARAM_RANGE    0x04U
#define USB_PROTO_ERR_STEP_ALIGN     0x05U
#define USB_PROTO_ERR_FLASH_FAIL     0x06U
#define USB_PROTO_ERR_UNSUPPORTED_VER 0x07U
#define USB_PROTO_ERR_BUSY           0x08U

/* 命令字 */
#define USB_PROTO_CMD_PING           0x01U
#define USB_PROTO_CMD_GET_DEV_INFO   0x02U
#define USB_PROTO_CMD_GET_SYS_STATUS 0x03U

#define USB_PROTO_CMD_GET_RES        0x10U
#define USB_PROTO_CMD_SET_RES        0x11U
#define USB_PROTO_CMD_STEP_RES       0x12U
#define USB_PROTO_CMD_SET_CODE       0x13U

#define USB_PROTO_CMD_GET_RELAYS     0x20U
#define USB_PROTO_CMD_SET_RELAY_WORD 0x21U
#define USB_PROTO_CMD_SET_RELAY_ONE  0x22U

#define USB_PROTO_CMD_GET_CONFIG     0x30U
#define USB_PROTO_CMD_SET_CONFIG     0x31U
#define USB_PROTO_CMD_FLASH_SAVE     0x32U
#define USB_PROTO_CMD_FLASH_LOAD     0x33U
#define USB_PROTO_CMD_FACTORY_RESET  0x34U

#define USB_PROTO_CMD_SET_PANEL_LOCK 0x40U
#define USB_PROTO_CMD_SET_EVENT_MASK 0x41U

#define USB_PROTO_EVT_RES_CHANGED    0x80U

/* 事件掩码与阻值变更来源 */
#define USB_PROTO_EVENT_MASK_RES     0x01U
#define USB_PROTO_SRC_PANEL          0x01U
#define USB_PROTO_SRC_SHELL          0x02U

/* 固件版本信息 */
#define USB_PROTO_FW_MAJOR           1U
#define USB_PROTO_FW_MINOR           0U
#define USB_PROTO_FW_PATCH           0U

/**
 * @brief  初始化上位机二进制协议解析器
 */
void UsbProto_Init(void);

/**
 * @brief  主循环非阻塞调度：从 USB CDC 读取字节并解析/应答协议帧
 */
void UsbProto_Process(void);

/**
 * @brief  当前面板 EC11 或 USART1 Shell 修改阻值时调用；若上位机开启了事件推送则主动上报
 * @param  source  USB_PROTO_SRC_PANEL(1) 或 USB_PROTO_SRC_SHELL(2)
 */
void UsbProto_NotifyResChanged(uint8_t source);

/**
 * @brief  获取当前事件上报掩码
 */
uint8_t UsbProto_GetEventMask(void);

#ifdef __cplusplus
}
#endif

#endif /* USB_PROTO_H */
