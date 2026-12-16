/**
 * @file    shell_port.h
 * @brief   CherrySH 串口终端移植层接口（基于 USART1 DMA + IDLE 中断）
 */
#ifndef SHELL_PORT_H
#define SHELL_PORT_H

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

int Shell_Init(void);
void Shell_Process(void);
int Shell_Printf(const char *format, ...);
uint32_t Shell_GetRxDropped(void);
uint32_t Shell_GetTxDropped(void);

#ifdef __cplusplus
}
#endif

#endif
