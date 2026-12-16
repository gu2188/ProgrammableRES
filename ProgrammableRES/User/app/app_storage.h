/**
 * @file    app_storage.h
 * @brief   STM32G474 片内 Flash 参数持久化存储接口（带版本号与硬件 CRC16 校验）
 */
#ifndef __APP_STORAGE_H__
#define __APP_STORAGE_H__

#include <stdbool.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define APP_CFG_MAGIC        0x50524553UL /* "PRES" */
#define APP_CFG_VERSION      0x0002U      /* v2: 默认开机 500.0 kΩ (全继电器释放) */

typedef enum {
    APP_BOOT_LAST_SAVED = 0U, /* 开机恢复上次保存的阻值 */
    APP_BOOT_1K_OHM     = 1U, /* 开机默认 1.0 kΩ */
    APP_BOOT_500K_OHM   = 2U  /* 开机默认 500.0 kΩ (全继电器释放) */
} AppBootMode_t;

typedef struct __attribute__((aligned(8))) {
    uint32_t magic;        /* APP_CFG_MAGIC */
    uint16_t version;      /* APP_CFG_VERSION */
    uint8_t  step_idx;     /* 0:100Ω, 1:1kΩ, 2:10kΩ, 3:100kΩ */
    uint8_t  boot_mode;    /* AppBootMode_t */
    uint32_t saved_ohm;    /* 100..500000, step 100 */
    uint8_t  invert_color; /* 0: 默认IPS显示, 1: 反显 */
    uint8_t  reserved;     /* 保留字节，填 0 */
    uint16_t crc16;        /* 硬件 CRC-16/MODBUS (覆盖前 14 字节) */
} AppConfig_t;

/**
 * @brief  获取默认出厂配置
 */
void AppStorage_GetDefault(AppConfig_t *cfg);

/**
 * @brief  从内部 Flash 末页加载配置并校验硬件 CRC16
 * @retval true 读出有效配置；false Flash 为空或校验失败（此时自动填入出厂默认）
 */
bool AppStorage_Load(AppConfig_t *cfg);

/**
 * @brief  计算硬件 CRC16 并写入内部 Flash 末页（自动兼容 DBANK=1 双Bank 2KB / DBANK=0 单Bank 4KB）
 * @retval true 写入并回读校验成功；false 擦除或写入失败
 */
bool AppStorage_Save(const AppConfig_t *cfg);

#ifdef __cplusplus
}
#endif

#endif /* __APP_STORAGE_H__ */
