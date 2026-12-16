/**
 * @file    prog_res.c
 * @brief   15 路 HRS1H 继电器串联旁路网络编码与 GPIO 驱动实现
 */
#include "prog_res.h"
#include <stdio.h>

typedef struct {
    GPIO_TypeDef *port;
    uint16_t      pin;
    uint32_t      weight_ohm;
} PRes_RelayDef_t;

/* CTRL_1..CTRL_15 对应原理图 RLY1..RLY15（旁路 R2..R16） */
static const PRes_RelayDef_t s_relays[PRES_RELAY_COUNT] = {
    { CTRL_1_GPIO_Port,  CTRL_1_Pin,  100U    }, /* RLY1:  R2  = 100Ω   (百位 bit0) */
    { CTRL_2_GPIO_Port,  CTRL_2_Pin,  200U    }, /* RLY2:  R3  = 200Ω   (百位 bit1) */
    { CTRL_3_GPIO_Port,  CTRL_3_Pin,  300U    }, /* RLY3:  R4  = 300Ω   (百位 bit2) */
    { CTRL_4_GPIO_Port,  CTRL_4_Pin,  300U    }, /* RLY4:  R5  = 300Ω   (百位 bit3) */
    { CTRL_5_GPIO_Port,  CTRL_5_Pin,  1000U   }, /* RLY5:  R6  = 1kΩ    (千位 bit0) */
    { CTRL_6_GPIO_Port,  CTRL_6_Pin,  2000U   }, /* RLY6:  R7  = 2kΩ    (千位 bit1) */
    { CTRL_7_GPIO_Port,  CTRL_7_Pin,  3000U   }, /* RLY7:  R8  = 3kΩ    (千位 bit2) */
    { CTRL_8_GPIO_Port,  CTRL_8_Pin,  3000U   }, /* RLY8:  R9  = 3kΩ    (千位 bit3) */
    { CTRL_9_GPIO_Port,  CTRL_9_Pin,  10000U  }, /* RLY9:  R10 = 10kΩ   (万位 bit0) */
    { CTRL_10_GPIO_Port, CTRL_10_Pin, 20000U  }, /* RLY10: R11 = 20kΩ   (万位 bit1) */
    { CTRL_11_GPIO_Port, CTRL_11_Pin, 30000U  }, /* RLY11: R12 = 30kΩ   (万位 bit2) */
    { CTRL_12_GPIO_Port, CTRL_12_Pin, 30000U  }, /* RLY12: R13 = 30kΩ   (万位 bit3) */
    { CTRL_13_GPIO_Port, CTRL_13_Pin, 100000U }, /* RLY13: R14 = 100kΩ  (十万位 bit0) */
    { CTRL_14_GPIO_Port, CTRL_14_Pin, 100000U }, /* RLY14: R15 = 100kΩ  (十万位 bit1) */
    { CTRL_15_GPIO_Port, CTRL_15_Pin, 200000U }  /* RLY15: R16 = 200kΩ  (十万位 bit2) */
};

/*
 * 1-2-3-3 权码表（bit0=1, bit1=2, bit2=3, bit3=3，位=1 表示该电阻串入）
 * 采用串入电阻数量最少的规范表示，与 Doc/程控电阻板_原理图驱动对照表.html 完全一致
 */
static const uint8_t s_code_1233[10] = {
    0x0U, /* 0: 0       (0000) */
    0x1U, /* 1: 1       (0001) */
    0x2U, /* 2: 2       (0010) */
    0x4U, /* 3: 3       (0100) */
    0x5U, /* 4: 1+3     (0101) */
    0x6U, /* 5: 2+3     (0110) */
    0xCU, /* 6: 3+3     (1100) */
    0xDU, /* 7: 1+3+3   (1101) */
    0xEU, /* 8: 2+3+3   (1110) */
    0xFU  /* 9: 1+2+3+3 (1111) */
};

/*
 * 1-1-2 权码表（bit0=100k, bit1=100k, bit2=200k，位=1 表示该电阻串入）
 */
static const uint8_t s_code_112[5] = {
    0x0U, /* 0: 0              (000) */
    0x1U, /* 1: 100k           (001) */
    0x4U, /* 2: 200k           (100) */
    0x5U, /* 3: 100k+200k      (101) */
    0x7U  /* 4: 100k+100k+200k (111) */
};

/* 上电默认全部 GPIO=0 -> 全部释放串入 = 500kΩ */
static uint16_t s_ctrl_word = 0x0000U;
static uint32_t s_cur_ohm   = PRES_MAX_OHM;

static void pres_apply_word(uint16_t ctrl_word)
{
    ctrl_word &= PRES_WORD_MASK;
    for (uint8_t i = 0U; i < PRES_RELAY_COUNT; ++i) {
        GPIO_PinState st = ((ctrl_word & (uint16_t)(1U << i)) != 0U)
                           ? GPIO_PIN_SET
                           : GPIO_PIN_RESET;
        HAL_GPIO_WritePin(s_relays[i].port, s_relays[i].pin, st);
    }
    s_ctrl_word = ctrl_word;
    s_cur_ohm   = PRes_CalcOhmFromWord(ctrl_word);
}

void PRes_Init(uint32_t init_ohm)
{
    (void)PRes_SetOhmClamped((int32_t)init_ohm);
}

bool PRes_CalcControlWord(uint32_t ohm, uint16_t *ctrl_word)
{
    if ((ctrl_word == NULL) ||
        (ohm < PRES_MIN_OHM) ||
        (ohm > PRES_MAX_OHM) ||
        ((ohm % PRES_STEP_OHM) != 0U)) {
        return false;
    }

    uint32_t code = (ohm - PRES_FIXED_OHM) / PRES_STEP_OHM; /* 0..4999 */
    uint32_t d0 = code % 10U;          /* 百位 0..9 */
    uint32_t d1 = (code / 10U) % 10U;  /* 千位 0..9 */
    uint32_t d2 = (code / 100U) % 10U; /* 万位 0..9 */
    uint32_t d3 = code / 1000U;        /* 十万位 0..4 */

    uint16_t series_mask = (uint16_t)(
        ((uint16_t)s_code_1233[d0])        |
        ((uint16_t)s_code_1233[d1] << 4U)  |
        ((uint16_t)s_code_1233[d2] << 8U)  |
        ((uint16_t)s_code_112[d3]  << 12U)
    );

    /* 串入位=1 -> 释放(GPIO=0)；串入位=0 -> 吸合旁路(GPIO=1) */
    *ctrl_word = (uint16_t)((~series_mask) & PRES_WORD_MASK);
    return true;
}

uint32_t PRes_CalcOhmFromWord(uint16_t ctrl_word)
{
    uint32_t total = PRES_FIXED_OHM;
    for (uint8_t i = 0U; i < PRES_RELAY_COUNT; ++i) {
        /* bit=0 表示释放 -> 该电阻串入 */
        if ((ctrl_word & (uint16_t)(1U << i)) == 0U) {
            total += s_relays[i].weight_ohm;
        }
    }
    return total;
}

bool PRes_SetOhm(uint32_t ohm)
{
    uint16_t word = 0U;
    if (!PRes_CalcControlWord(ohm, &word)) {
        return false;
    }
    pres_apply_word(word);
    return true;
}

uint32_t PRes_SetOhmClamped(int32_t ohm)
{
    uint32_t clamped;
    if (ohm <= (int32_t)PRES_MIN_OHM) {
        clamped = PRES_MIN_OHM;
    } else if (ohm >= (int32_t)PRES_MAX_OHM) {
        clamped = PRES_MAX_OHM;
    } else {
        /* 四舍五入到最近的 100Ω 步进 */
        clamped = (((uint32_t)ohm + (PRES_STEP_OHM / 2U)) / PRES_STEP_OHM) * PRES_STEP_OHM;
        if (clamped < PRES_MIN_OHM) {
            clamped = PRES_MIN_OHM;
        } else if (clamped > PRES_MAX_OHM) {
            clamped = PRES_MAX_OHM;
        }
    }

    (void)PRes_SetOhm(clamped);
    return s_cur_ohm;
}

uint32_t PRes_StepOhm(int32_t delta_ohm)
{
    int64_t next = (int64_t)s_cur_ohm + (int64_t)delta_ohm;
    if (next < (int64_t)PRES_MIN_OHM) {
        next = (int64_t)PRES_MIN_OHM;
    } else if (next > (int64_t)PRES_MAX_OHM) {
        next = (int64_t)PRES_MAX_OHM;
    }
    return PRes_SetOhmClamped((int32_t)next);
}

bool PRes_SetCode(uint16_t code)
{
    if (code > PRES_MAX_CODE) {
        return false;
    }
    return PRes_SetOhm(PRES_FIXED_OHM + ((uint32_t)code * PRES_STEP_OHM));
}

void PRes_SetControlWord(uint16_t ctrl_word)
{
    pres_apply_word(ctrl_word);
}

uint32_t PRes_GetOhm(void)
{
    return s_cur_ohm;
}

uint16_t PRes_GetCode(void)
{
    return (uint16_t)((s_cur_ohm - PRES_FIXED_OHM) / PRES_STEP_OHM);
}

uint16_t PRes_GetControlWord(void)
{
    return s_ctrl_word;
}

bool PRes_IsRelayOn(uint8_t relay_idx)
{
    if ((relay_idx < 1U) || (relay_idx > PRES_RELAY_COUNT)) {
        return false;
    }
    return ((s_ctrl_word & (uint16_t)(1U << (relay_idx - 1U))) != 0U);
}

uint8_t PRes_GetOnCount(void)
{
    uint8_t cnt = 0U;
    uint16_t w = s_ctrl_word & PRES_WORD_MASK;
    while (w != 0U) {
        cnt += (uint8_t)(w & 1U);
        w >>= 1U;
    }
    return cnt;
}

void PRes_FormatOhm(uint32_t ohm, char *buf, size_t buf_size)
{
    if ((buf == NULL) || (buf_size == 0U)) {
        return;
    }

    if (ohm < 1000U) {
        (void)snprintf(buf, buf_size, "%lu Ohm", (unsigned long)ohm);
    } else {
        uint32_t k_int = ohm / 1000U;
        uint32_t k_dec = (ohm % 1000U) / 100U;
        (void)snprintf(buf, buf_size, "%lu.%lu kOhm", (unsigned long)k_int, (unsigned long)k_dec);
    }
}
