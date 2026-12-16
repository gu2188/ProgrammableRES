/**
 * @file    prog_res.h
 * @brief   15 路继电器串联旁路程控电阻驱动接口（100Ω ~ 500kΩ，100Ω 步进，共 5000 档）
 */
#ifndef __PROG_RES_H__
#define __PROG_RES_H__

#include "main.h"
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/* ==========================================================================
 * 程控电阻板参数（依据 Doc/程控电阻板_原理图驱动对照表.html）
 * - R1 = 100Ω 固定串入，无继电器旁路
 * - RLY1..RLY15（对应 CTRL_1..CTRL_15）分别旁路 R2..R16
 * - 极性：GPIO = 0 (释放) -> 电阻串入；GPIO = 1 (吸合) -> 电阻旁路
 * - 权码：百/千/万位采用 1-2-3-3 权码，十万位采用 1-1-2 权码
 *         统一采用“串入电阻数量最少”的规范表示（误差累积最小）
 * ========================================================================== */
#define PRES_RELAY_COUNT    15U
#define PRES_FIXED_OHM      100U
#define PRES_MIN_OHM        100U
#define PRES_MAX_OHM        500000U
#define PRES_STEP_OHM       100U
#define PRES_MAX_CODE       4999U       /* code = (ohm - 100) / 100, 0..4999 */
#define PRES_WORD_MASK      0x7FFFU     /* 15-bit 控制字：bit0=RLY1 .. bit14=RLY15 */

/**
 * @brief  初始化程控电阻并立即输出指定阻值
 * @param  init_ohm 初始目标阻值 (100..500000，步进 100Ω；若非法则钳位对齐)
 */
void PRes_Init(uint32_t init_ohm);

/**
 * @brief  将目标阻值换算为 15-bit 继电器控制字（纯计算，不操作 GPIO）
 * @param  ohm        目标阻值 (100..500000，必须为 100 的整数倍)
 * @param  ctrl_word  输出控制字（bit0=RLY1 .. bit14=RLY15，1=吸合旁路，0=释放串入）
 * @retval true 换算成功；false 阻值超出范围或非 100Ω 步进
 */
bool PRes_CalcControlWord(uint32_t ohm, uint16_t *ctrl_word);

/**
 * @brief  由 15-bit 控制字反算实际串入回路的总阻值（用于校验或原始字控制）
 * @param  ctrl_word  15-bit 控制字（1=吸合旁路，0=释放串入）
 * @retval 实际阻值 (Ω)
 */
uint32_t PRes_CalcOhmFromWord(uint16_t ctrl_word);

/**
 * @brief  设置目标阻值并驱动 CTRL_1..CTRL_15（严格校验范围与步进）
 * @param  ohm  目标阻值 (100..500000，步进 100Ω)
 * @retval true 设置成功；false 参数非法（不改变硬件输出）
 */
bool PRes_SetOhm(uint32_t ohm);

/**
 * @brief  将任意阻值就近对齐到 100Ω 步进并钳位到 [100, 500000] 后输出
 * @param  ohm  目标阻值（允许传入负数或越界值，自动钳位）
 * @retval 实际生效的阻值 (Ω)
 */
uint32_t PRes_SetOhmClamped(int32_t ohm);

/**
 * @brief  在当前阻值基础上增减 delta_ohm（自动钳位并对齐 100Ω 步进）
 * @param  delta_ohm  增量 (Ω)，可正可负
 * @retval 调整后的实际阻值 (Ω)
 */
uint32_t PRes_StepOhm(int32_t delta_ohm);

/**
 * @brief  按档位代码设置阻值（ohm = 100 + code * 100）
 * @param  code  档位代码 0..4999
 * @retval true 设置成功；false code > 4999
 */
bool PRes_SetCode(uint16_t code);

/**
 * @brief  直接输出原始 15-bit 继电器控制字（用于单路调试/校准）
 * @param  ctrl_word  bit0=CTRL_1(RLY1) .. bit14=CTRL_15(RLY15)，1=吸合旁路
 */
void PRes_SetControlWord(uint16_t ctrl_word);

/**
 * @brief  获取当前输出阻值 (Ω)
 */
uint32_t PRes_GetOhm(void);

/**
 * @brief  获取当前档位代码 (0..4999)
 */
uint16_t PRes_GetCode(void);

/**
 * @brief  获取当前 15-bit 控制字（bit0=RLY1 .. bit14=RLY15，1=吸合）
 */
uint16_t PRes_GetControlWord(void);

/**
 * @brief  查询指定继电器是否吸合
 * @param  relay_idx  继电器编号 1..15（对应 RLY1..RLY15）
 * @retval true 吸合(旁路，GPIO=1)；false 释放(串入，GPIO=0) 或编号非法
 */
bool PRes_IsRelayOn(uint8_t relay_idx);

/**
 * @brief  统计当前吸合的继电器数量 (0..15)
 */
uint8_t PRes_GetOnCount(void);

/**
 * @brief  格式化阻值为便于屏幕显示的字符串（如 "100 Ohm"、"1.2 kOhm"、"250.0 kOhm"）
 * @param  ohm       阻值 (Ω)
 * @param  buf       输出缓冲区
 * @param  buf_size  缓冲区字节数
 */
void PRes_FormatOhm(uint32_t ohm, char *buf, size_t buf_size);

#ifdef __cplusplus
}
#endif

#endif /* __PROG_RES_H__ */
