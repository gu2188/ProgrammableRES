/**
 * @file    ui.h
 * @brief   板载 SCGUI 翡翠绿工业五页人机交互界面接口
 */
#ifndef __UI_H__
#define __UI_H__

#include <stdbool.h>
#include <stdint.h>
#include "app_storage.h"

#ifdef __cplusplus
extern "C" {
#endif

/**
 * @brief  初始化应用层（读取 Flash 参数、初始化屏幕、继电器和 EC11，并绘制中文主界面）
 * @note   请在 MX_GPIO_Init / MX_SPI1_Init / MX_CRC_Init / MX_TIM17_Init 之后调用
 */
void UI_Init(void);

/**
 * @brief  主循环非阻塞调度函数（处理 EC11 旋转/按键事件、更新继电器与局部刷新屏幕）
 * @note   请在 main() 的 while(1) 中持续调用
 */
void UI_Process(void);

/**
 * @brief  当外部命令修改了阻值时，调用此函数通知 UI 局部刷新
 */
void UI_NotifyResistanceChanged(void);
void UI_GetConfig(AppConfig_t *config);
bool UI_ApplyConfig(const AppConfig_t *config);
void UI_SetPanelLock(bool locked);
bool UI_IsPanelLocked(void);

#ifdef __cplusplus
}
#endif

#endif /* __UI_H__ */
