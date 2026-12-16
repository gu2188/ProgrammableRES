/**
 * @file    app_storage.c
 * @brief   STM32G474 片内 Flash 用户配置页读写与校验实现（支持单/双 Bank 自动识别）
 */
#include "app_storage.h"
#include "crc.h"
#include "main.h"
#include "prog_res.h"
#include <stddef.h>
#include <string.h>

_Static_assert(sizeof(AppConfig_t) == 16U, "AppConfig_t must be 16 bytes (2 double-words)");
_Static_assert(offsetof(AppConfig_t, crc16) == 14U, "crc16 must be at offset 14");

/*
 * STM32G474CBT6 (128 KB Flash: 0x0800_0000 ~ 0x0801_FFFF)
 * - DBANK = 1 (默认双 Bank): Bank2 共 32 页 × 2 KB -> 末页 Page 31 = 0x0801_F800
 * - DBANK = 0 (单 Bank)    : Bank1 共 32 页 × 4 KB -> 末页 Page 31 = 0x0801_F000
 */
#define APP_FLASH_ADDR_DBANK1   0x0801F800UL
#define APP_FLASH_ADDR_DBANK0   0x0801F000UL
#define APP_FLASH_LAST_PAGE     31U

static bool storage_is_dual_bank(void)
{
    return ((FLASH->OPTR & FLASH_OPTR_DBANK) != 0U);
}

static uint32_t storage_get_addr(void)
{
    return storage_is_dual_bank() ? APP_FLASH_ADDR_DBANK1 : APP_FLASH_ADDR_DBANK0;
}

static uint16_t storage_calc_crc16(const AppConfig_t *cfg)
{
    /* hcrc 已在 CubeMX 配置为标准 CRC-16/MODBUS, InputDataFormat = BYTES */
    return (uint16_t)HAL_CRC_Calculate(&hcrc, (uint32_t *)(const void *)cfg, offsetof(AppConfig_t, crc16));
}

static bool storage_validate(const AppConfig_t *cfg)
{
    if ((cfg->magic != APP_CFG_MAGIC) || (cfg->version != APP_CFG_VERSION)) {
        return false;
    }
    if ((cfg->step_idx > 3U) || (cfg->boot_mode > (uint8_t)APP_BOOT_500K_OHM) || (cfg->invert_color > 1U)) {
        return false;
    }
    if ((cfg->saved_ohm < PRES_MIN_OHM) || (cfg->saved_ohm > PRES_MAX_OHM) ||
        ((cfg->saved_ohm % PRES_STEP_OHM) != 0U)) {
        return false;
    }
    return (storage_calc_crc16(cfg) == cfg->crc16);
}

void AppStorage_GetDefault(AppConfig_t *cfg)
{
    if (cfg == NULL) {
        return;
    }
    memset(cfg, 0, sizeof(*cfg));
    cfg->magic        = APP_CFG_MAGIC;
    cfg->version      = APP_CFG_VERSION;
    cfg->step_idx     = 1U;                      /* 默认步进 1kΩ */
    cfg->boot_mode    = (uint8_t)APP_BOOT_500K_OHM; /* 默认开机 500.0 kΩ (全继电器释放，零吸合功耗) */
    cfg->saved_ohm    = PRES_MAX_OHM;            /* 默认 500.0 kΩ */
    cfg->invert_color = 0U;
    cfg->reserved     = 0U;
    cfg->crc16        = storage_calc_crc16(cfg);
}

bool AppStorage_Load(AppConfig_t *cfg)
{
    if (cfg == NULL) {
        return false;
    }

    AppConfig_t tmp;
    uint32_t addr = storage_get_addr();
    memcpy(&tmp, (const void *)addr, sizeof(tmp));

    if (storage_validate(&tmp)) {
        *cfg = tmp;
        return true;
    }

    AppStorage_GetDefault(cfg);
    return false;
}

bool AppStorage_Save(const AppConfig_t *cfg)
{
    if (cfg == NULL) {
        return false;
    }

    AppConfig_t to_write = *cfg;
    to_write.magic    = APP_CFG_MAGIC;
    to_write.version  = APP_CFG_VERSION;
    to_write.reserved = 0U;
    to_write.crc16    = storage_calc_crc16(&to_write);

    uint32_t addr = storage_get_addr();
    FLASH_EraseInitTypeDef erase = {0};
    uint32_t page_error = 0U;

    erase.TypeErase = FLASH_TYPEERASE_PAGES;
    erase.Banks     = storage_is_dual_bank() ? FLASH_BANK_2 : FLASH_BANK_1;
    erase.Page      = APP_FLASH_LAST_PAGE;
    erase.NbPages   = 1U;

    if (HAL_FLASH_Unlock() != HAL_OK) {
        return false;
    }

    __HAL_FLASH_CLEAR_FLAG(FLASH_FLAG_ALL_ERRORS);

    bool ok = true;
    if (HAL_FLASHEx_Erase(&erase, &page_error) != HAL_OK) {
        ok = false;
    }

    if (ok) {
        uint64_t dw[2];
        memcpy(dw, &to_write, sizeof(dw));
        for (uint32_t i = 0U; i < 2U; ++i) {
            if (HAL_FLASH_Program(FLASH_TYPEPROGRAM_DOUBLEWORD, addr + (i * 8U), dw[i]) != HAL_OK) {
                ok = false;
                break;
            }
        }
    }

    (void)HAL_FLASH_Lock();

    if (ok) {
        AppConfig_t verify;
        memcpy(&verify, (const void *)addr, sizeof(verify));
        ok = (memcmp(&verify, &to_write, sizeof(verify)) == 0);
    }

    return ok;
}
