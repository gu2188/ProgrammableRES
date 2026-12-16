/**
 * @file    ec11.c
 * @brief   EC11 旋转编码器双沿 EXTI 格雷码正交解码与 1ms 按键状态机实现
 */
#include "ec11.h"

/*
 * 格雷码正交解码查表：index = (old_state << 2) | new_state
 * state = (A << 1) | B，其中 1 = 高电平(OFF/断开)，0 = 低电平(ON/闭合)
 *
 * 对照 EC1106S 规格书 <Fig 1>：
 *   顺时针 (C.W.)：  11 -> 01 -> 00 -> 10 -> 11  (A 超前 B 90度) => +1
 *   逆时针 (C.C.W.)：11 -> 10 -> 00 -> 01 -> 11  (B 超前 A 90度) => -1
 *
 * 正交查表天然抗单相抖动（如 00->10->00 净增量为 +1-1=0）。
 */
static const int8_t s_qdec_lut[16] = {
     0, -1, +1,  0,   /* old = 00 -> new = 00, 01(-1), 10(+1), 11 */
    +1,  0,  0, -1,   /* old = 01 -> new = 00(+1), 01, 10, 11(-1) */
    -1,  0,  0, +1,   /* old = 10 -> new = 00(-1), 01, 10, 11(+1) */
     0, +1, -1,  0    /* old = 11 -> new = 00, 01(+1), 10(-1), 11 */
};

static volatile uint8_t  s_ab_state    = 0U;
static volatile int8_t   s_step_acc    = 0;
static volatile uint16_t s_idle_ms     = 0U;
static volatile int32_t  s_delta       = 0;
static volatile int32_t  s_pos         = 0;
static volatile uint32_t s_irq_a_cnt   = 0U;
static volatile uint32_t s_irq_b_cnt   = 0U;
static volatile uint32_t s_invalid_cnt = 0U;

/* 按键消抖与短/长按状态 */
static bool     s_key_stable    = false;   /* 消抖后的稳定状态：true=按下 */
static bool     s_key_long_sent = false;   /* 本次按下是否已触发长按 */
static uint16_t s_key_deb_cnt   = 0U;
static uint16_t s_key_hold_ms   = 0U;
static volatile EC11_KeyEvent_t s_key_event = EC11_KEY_NONE;

static inline uint8_t ec11_read_ab(void)
{
    uint8_t a = (HAL_GPIO_ReadPin(EC11_A_GPIO_Port, EC11_A_Pin) == GPIO_PIN_SET) ? 1U : 0U;
    uint8_t b = (HAL_GPIO_ReadPin(EC11_B_GPIO_Port, EC11_B_Pin) == GPIO_PIN_SET) ? 1U : 0U;
    return (uint8_t)((a << 1U) | b);
}

static inline bool ec11_read_key_raw(void)
{
    /* 按下导通到 GND -> 低电平有效 */
    return (HAL_GPIO_ReadPin(EC11_KEY_GPIO_Port, EC11_KEY_Pin) == GPIO_PIN_RESET);
}

/* 必须在关中断或更高优先级 EXTI 互斥上下文中调用 */
static void ec11_decode_ab_locked(void)
{
    uint8_t new_ab = ec11_read_ab();
    if (new_ab == s_ab_state) {
        return;
    }

    int8_t step = s_qdec_lut[((uint8_t)(s_ab_state << 2U)) | new_ab];
    s_ab_state = new_ab;
    s_idle_ms  = 0U;

    if (step == 0) {
        s_invalid_cnt++;
        return;
    }

    int8_t acc = (int8_t)(s_step_acc + step);
    if (acc >= EC11_STEPS_PER_DETENT) {
        int32_t dir = (EC11_INVERT_DIR != 0) ? -1 : +1;
        s_delta += dir;
        s_pos   += dir;
        acc = (int8_t)(acc - EC11_STEPS_PER_DETENT);
    } else if (acc <= -EC11_STEPS_PER_DETENT) {
        int32_t dir = (EC11_INVERT_DIR != 0) ? +1 : -1;
        s_delta += dir;
        s_pos   += dir;
        acc = (int8_t)(acc + EC11_STEPS_PER_DETENT);
    }
    s_step_acc = acc;
}

void EC11_Init(void)
{
    GPIO_InitTypeDef gpio = {0};

    /* A/B 相统一配置为双沿 EXTI 中断（外部已有 10k 上拉 + 100nF 滤波），实现微秒级无漏沿解码 */
    HAL_NVIC_DisableIRQ(KEY_A_EXTI_IRQn);
    HAL_NVIC_DisableIRQ(KEY_B_EXTI_IRQn);
    HAL_NVIC_DisableIRQ(KEY_C_EXTI_IRQn);

    gpio.Pin  = EC11_A_Pin | EC11_B_Pin;
    gpio.Mode = GPIO_MODE_IT_RISING_FALLING;
    gpio.Pull = GPIO_NOPULL;
    HAL_GPIO_Init(EC11_A_GPIO_Port, &gpio);

    /* 按键由 TIM17 1ms 消抖扫描，关闭无用 EXTI2 中断 */
    gpio.Pin  = EC11_KEY_Pin;
    gpio.Mode = GPIO_MODE_INPUT;
    gpio.Pull = GPIO_NOPULL;
    HAL_GPIO_Init(EC11_KEY_GPIO_Port, &gpio);

    __HAL_GPIO_EXTI_CLEAR_IT(EC11_A_Pin | EC11_B_Pin | EC11_KEY_Pin);

    s_ab_state      = ec11_read_ab();
    s_step_acc      = 0;
    s_idle_ms       = 0U;
    s_delta         = 0;
    s_pos           = 0;
    s_irq_a_cnt     = 0U;
    s_irq_b_cnt     = 0U;
    s_invalid_cnt   = 0U;

    s_key_stable    = ec11_read_key_raw();
    s_key_long_sent = false;
    s_key_deb_cnt   = 0U;
    s_key_hold_ms   = 0U;
    s_key_event     = EC11_KEY_NONE;

    HAL_NVIC_SetPriority(KEY_A_EXTI_IRQn, 2, 0);
    HAL_NVIC_EnableIRQ(KEY_A_EXTI_IRQn);
    HAL_NVIC_SetPriority(KEY_B_EXTI_IRQn, 2, 0);
    HAL_NVIC_EnableIRQ(KEY_B_EXTI_IRQn);
}

void EC11_EXTI_Callback(uint16_t gpio_pin)
{
    uint32_t primask = __get_PRIMASK();
    __disable_irq();
    if (gpio_pin == EC11_A_Pin) {
        s_irq_a_cnt++;
    } else if (gpio_pin == EC11_B_Pin) {
        s_irq_b_cnt++;
    }
    ec11_decode_ab_locked();
    if (primask == 0U) {
        __enable_irq();
    }
}

void HAL_GPIO_EXTI_Callback(uint16_t GPIO_Pin)
{
    if ((GPIO_Pin == EC11_A_Pin) || (GPIO_Pin == EC11_B_Pin)) {
        EC11_EXTI_Callback(GPIO_Pin);
    }
}

void EC11_Tick1ms(void)
{
    /* 1. 兜底采样与静止超时归零（主路径已由 EXTI0/EXTI1 双沿微秒级捕获） */
    uint32_t primask = __get_PRIMASK();
    __disable_irq();
    ec11_decode_ab_locked();
    if (s_step_acc != 0) {
        if (s_idle_ms < EC11_IDLE_RESYNC_MS) {
            s_idle_ms++;
        } else {
            s_step_acc = 0;
            s_idle_ms  = 0U;
        }
    }
    if (primask == 0U) {
        __enable_irq();
    }

    /* 2. 按键消抖与短/长按检测 */
    bool raw_pressed = ec11_read_key_raw();
    if (raw_pressed != s_key_stable) {
        if (++s_key_deb_cnt >= EC11_KEY_DEBOUNCE_MS) {
            s_key_deb_cnt = 0U;
            s_key_stable  = raw_pressed;

            if (s_key_stable) {
                /* 确认按下 */
                s_key_hold_ms   = 0U;
                s_key_long_sent = false;
            } else {
                /* 确认松开：若未触发过长按，则产生短按事件 */
                if (!s_key_long_sent) {
                    s_key_event = EC11_KEY_SHORT_PRESS;
                }
                s_key_hold_ms   = 0U;
                s_key_long_sent = false;
            }
        }
    } else {
        s_key_deb_cnt = 0U;
        if (s_key_stable && !s_key_long_sent) {
            if (++s_key_hold_ms >= EC11_KEY_LONG_PRESS_MS) {
                s_key_long_sent = true;
                s_key_event     = EC11_KEY_LONG_PRESS;
            }
        }
    }
}

void EC11_GetDebugInfo(EC11_DebugInfo_t *info)
{
    if (info == NULL) {
        return;
    }

    uint32_t primask = __get_PRIMASK();
    __disable_irq();
    info->pin_a       = (HAL_GPIO_ReadPin(EC11_A_GPIO_Port, EC11_A_Pin) == GPIO_PIN_SET) ? 1U : 0U;
    info->pin_b       = (HAL_GPIO_ReadPin(EC11_B_GPIO_Port, EC11_B_Pin) == GPIO_PIN_SET) ? 1U : 0U;
    info->pin_key     = (HAL_GPIO_ReadPin(EC11_KEY_GPIO_Port, EC11_KEY_Pin) == GPIO_PIN_SET) ? 1U : 0U;
    info->step_acc    = s_step_acc;
    info->position    = s_pos;
    info->irq_a_cnt   = s_irq_a_cnt;
    info->irq_b_cnt   = s_irq_b_cnt;
    info->invalid_cnt = s_invalid_cnt;
    if (primask == 0U) {
        __enable_irq();
    }
}

int32_t EC11_GetDelta(void)
{
    uint32_t primask = __get_PRIMASK();
    __disable_irq();
    int32_t d = s_delta;
    s_delta = 0;
    if (primask == 0U) {
        __enable_irq();
    }
    return d;
}

int32_t EC11_GetPosition(void)
{
    return s_pos;
}

void EC11_SetPosition(int32_t pos)
{
    uint32_t primask = __get_PRIMASK();
    __disable_irq();
    s_pos = pos;
    if (primask == 0U) {
        __enable_irq();
    }
}

EC11_KeyEvent_t EC11_GetKeyEvent(void)
{
    uint32_t primask = __get_PRIMASK();
    __disable_irq();
    EC11_KeyEvent_t ev = s_key_event;
    s_key_event = EC11_KEY_NONE;
    if (primask == 0U) {
        __enable_irq();
    }
    return ev;
}

bool EC11_IsKeyPressed(void)
{
    return s_key_stable;
}
