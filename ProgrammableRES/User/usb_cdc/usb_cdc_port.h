/**
 * @file    usb_cdc_port.h
 * @brief   CherryUSB CDC ACM 虚拟串口移植接口（提供上位机通信通道）
 */
#ifndef USB_CDC_PORT_H
#define USB_CDC_PORT_H

#include <stdbool.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef struct {
    uint32_t baudrate;
    uint8_t  stop_bits;   /* 0: 1 bit, 1: 1.5 bits, 2: 2 bits */
    uint8_t  parity;      /* 0: None, 1: Odd, 2: Even, 3: Mark, 4: Space */
    uint8_t  data_bits;   /* 5, 6, 7, 8 */
} UsbCdc_LineCoding_t;

typedef struct {
    bool     configured;  /* USB 主机枚举完成 */
    bool     dtr_active;  /* 上位机串口已打开 (DTR=1) */
    uint32_t rx_bytes;    /* 累计接收字节数 */
    uint32_t tx_bytes;    /* 累计发送字节数 */
    uint32_t rx_dropped;  /* RX 环形缓冲满丢弃字节数 */
    uint32_t tx_dropped;  /* 未连接/未开串口/TX 满丢弃字节数 */
} UsbCdc_Stats_t;

/**
 * @brief  初始化 CherryUSB FSDEV + CDC ACM 虚拟串口（开启 HSI48 + CRS 校准）
 */
void UsbCdc_Init(void);

/**
 * @brief  主循环非阻塞调度（补充拉起待发 TX 数据）
 */
void UsbCdc_Process(void);

/**
 * @brief  查询虚拟串口是否就绪（已枚举且上位机已打开 DTR）
 */
bool UsbCdc_IsReady(void);

/**
 * @brief  查询 USB 设备是否已完成枚举（不含 DTR 状态）
 */
bool UsbCdc_IsConfigured(void);

/**
 * @brief  查询 RX 环形缓冲当前可读字节数
 */
uint16_t UsbCdc_Available(void);

/**
 * @brief  非阻塞读取已接收的数据
 * @retval 实际读出的字节数
 */
uint16_t UsbCdc_Read(uint8_t *buf, uint16_t max_len);

/**
 * @brief  非阻塞写入待发送数据（自动 64B 分包 + ZLP 补发）
 * @retval 实际入队的字节数（未就绪或缓冲满时返回 0 或部分长度）
 */
uint16_t UsbCdc_Write(const uint8_t *buf, uint16_t len);

/**
 * @brief  获取上位机设置的串口波特率等 LineCoding 参数
 */
void UsbCdc_GetLineCoding(UsbCdc_LineCoding_t *coding);

/**
 * @brief  获取运行状态与收发计数统计
 */
void UsbCdc_GetStats(UsbCdc_Stats_t *stats);

#ifdef __cplusplus
}
#endif

#endif /* USB_CDC_PORT_H */
