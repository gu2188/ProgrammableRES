/**
 * @file    ec11.h
 * @brief   EC11 旋转编码器驱动接口（A/B 双沿 EXTI 正交解码 + 按键短/长按消抖）
 */
#ifndef __EC11_H__
#define __EC11_H__

#include "main.h"
#include <stdbool.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/* ==========================================================================
 * 硬件引脚绑定（与 CubeMX 生成的 main.h 宏保持一致）
 * 原理图：EC1106S，A/B/C 均外部 10k 上拉 + 100nF 滤波，闭合/按下为低电平
 * ========================================================================== */
#define EC11_A_GPIO_Port        KEY_A_GPIO_Port
#define EC11_A_Pin              KEY_A_Pin
#define EC11_B_GPIO_Port        KEY_B_GPIO_Port
#define EC11_B_Pin              KEY_B_Pin
#define EC11_KEY_GPIO_Port      KEY_C_GPIO_Port
#define EC11_KEY_Pin            KEY_C_Pin

/* ==========================================================================
 * 参数配置
 * 依据手册 <Fig 1> 波形：每转一格（相邻虚线卡点）经历半个周期 = 2 次正交跳变
 * 定位点交替落在 (A=0,B=0) 与 (A=1,B=1)
 * ========================================================================== */
#define EC11_STEPS_PER_DETENT   4       /* 整周期型 1 格 1 步（半周期型 2 格 1 步） */
#define EC11_INVERT_DIR         0       /* 若顺逆时针方向需互换，改为 1 */
#define EC11_KEY_DEBOUNCE_MS    20U     /* 按键消抖时间 (ms) */
#define EC11_KEY_LONG_PRESS_MS  800U    /* 长按判定时间 (ms) */
#define EC11_IDLE_RESYNC_MS     800U    /* 静止超时后归零残留子步计数 (ms) */

typedef enum {
    EC11_KEY_NONE = 0,
    EC11_KEY_SHORT_PRESS,               /* 短按（松开时触发） */
    EC11_KEY_LONG_PRESS                 /* 长按（按住达到阈值时触发一次） */
} EC11_KeyEvent_t;

typedef struct {
    uint8_t  pin_a;                     /* PA0 当前电平 (0/1) */
    uint8_t  pin_b;                     /* PA1 当前电平 (0/1) */
    uint8_t  pin_key;                   /* PA2 当前电平 (0=按下, 1=松开) */
    int8_t   step_acc;                  /* 当前子步累加值 */
    int32_t  position;                  /* 累计定位格数 */
    uint32_t irq_a_cnt;                 /* KEY_A EXTI 双沿中断触发次数 */
    uint32_t irq_b_cnt;                 /* KEY_B EXTI 双沿中断触发次数 */
    uint32_t invalid_cnt;               /* 非法双相同时跳变计数 */
} EC11_DebugInfo_t;

/**
 * @brief  初始化 EC11 编码器（自动将 KEY_A/B 设为双沿 EXTI 中断，KEY_C 设为轮询输入）
 */
void EC11_Init(void);

/**
 * @brief  A/B 双沿 EXTI 中断处理入口（已由 HAL_GPIO_EXTI_Callback 自动调用）
 */
void EC11_EXTI_Callback(uint16_t gpio_pin);

/**
 * @brief  1ms 周期扫描函数（处理按键消抖、静止半步同步与防漏沿兜底）
 */
void EC11_Tick1ms(void);

/**
 * @brief  读取并清零自上次调用以来的旋钮格数增量
 * @retval >0 顺时针 (CW) 格数；<0 逆时针 (CCW) 格数；0 无变化
 */
int32_t EC11_GetDelta(void);

/**
 * @brief  获取累计位置计数（不会清零）
 */
int32_t EC11_GetPosition(void);

/**
 * @brief  重置累计位置计数为指定值
 */
void EC11_SetPosition(int32_t pos);

/**
 * @brief  读取并清除按键事件（短按 / 长按）
 */
EC11_KeyEvent_t EC11_GetKeyEvent(void);

/**
 * @brief  查询按键当前消抖后的按下状态
 * @retval true 按下，false 松开
 */
bool EC11_IsKeyPressed(void);

/**
 * @brief  获取当前引脚电平与中断统计（供 CherrySH ec11 命令诊断）
 */
void EC11_GetDebugInfo(EC11_DebugInfo_t *info);

#ifdef __cplusplus
}
#endif

#endif /* __EC11_H__ */
