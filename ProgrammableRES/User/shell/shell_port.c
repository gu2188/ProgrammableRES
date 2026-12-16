/**
 * @file    shell_port.c
 * @brief   CherrySH 串口终端底层收发与环形缓冲移植实现
 */
#include "shell_port.h"
#include "csh.h"
#include "cherryrl/chry_readline.h"
#include "usart.h"
#include <stdarg.h>
#include <stdio.h>
#include <string.h>

#define SHELL_RX_DMA_SIZE  128U
#define SHELL_RX_RING_SIZE 512U
#define SHELL_RX_RING_MASK (SHELL_RX_RING_SIZE - 1U)
#define SHELL_TX_RING_SIZE 4096U
#define SHELL_TX_RING_MASK (SHELL_TX_RING_SIZE - 1U)

#if defined(__ARMCC_VERSION) && (__ARMCC_VERSION >= 6010050)
__attribute__((weak)) size_t strnlen(const char *text, size_t max_length)
{
    const char *end = (const char *)memchr(text, '\0', max_length);
    return (end == NULL) ? max_length : (size_t)(end - text);
}
#endif

static chry_shell_t s_shell;
static uint8_t s_dma_buffer[SHELL_RX_DMA_SIZE];
static volatile uint16_t s_ring_head;
static volatile uint16_t s_ring_tail;
static volatile uint32_t s_rx_dropped;
static uint16_t s_dma_last_position;
static volatile uint8_t s_rx_restart_pending;
static volatile uint16_t s_tx_head;
static volatile uint16_t s_tx_tail;
static volatile uint16_t s_tx_dma_size;
static volatile uint8_t s_tx_active;
static volatile uint32_t s_tx_dropped;
static uint8_t s_initialized;
static uint8_t s_shell_initialized;
static uint8_t s_login_complete;
static uint8_t s_last_rx_was_cr;

static uint8_t s_rx_ring[SHELL_RX_RING_SIZE];
static uint8_t s_tx_ring[SHELL_TX_RING_SIZE];
static char s_prompt_buffer[128];
static char s_history_buffer[256];
static char s_line_buffer[CONFIG_CSH_LNBUFF_SIZE];

#define __ENV_PATH "/sbin:/bin"
static const char s_environment_path[] = __ENV_PATH;
CSH_RVAR_EXPORT(s_environment_path, PATH, sizeof(__ENV_PATH));

#define __ENV_ZERO ""
static const char s_environment_zero[] = __ENV_ZERO;
CSH_RVAR_EXPORT(s_environment_zero, ZERO, sizeof(__ENV_ZERO));

extern const int FSymTab$$Base;
extern const int FSymTab$$Limit;
extern const int VSymTab$$Base;
extern const int VSymTab$$Limit;

static void shell_rx_write_byte(uint8_t value)
{
    uint16_t head = s_ring_head;
    uint16_t next = (uint16_t)((head + 1U) & SHELL_RX_RING_MASK);

    if (next == s_ring_tail) {
        ++s_rx_dropped;
        return;
    }

    s_rx_ring[head] = value;
    s_ring_head = next;
}

static uint16_t shell_sput(chry_readline_t *readline, const void *data, uint16_t size)
{
    const uint8_t *source = (const uint8_t *)data;
    uint16_t head;
    uint16_t tail;
    uint16_t pending;
    uint16_t available;
    uint16_t count;

    (void)readline;

    if ((data == NULL) || (size == 0U)) {
        return 0U;
    }

    head = s_tx_head;
    tail = s_tx_tail;
    pending = (uint16_t)((head - tail) & SHELL_TX_RING_MASK);
    available = (uint16_t)(SHELL_TX_RING_MASK - pending);
    count = (size < available) ? size : available;

    for (uint16_t index = 0U; index < count; ++index) {
        s_tx_ring[head] = source[index];
        head = (uint16_t)((head + 1U) & SHELL_TX_RING_MASK);
    }

    s_tx_head = head;
    s_tx_dropped += (uint32_t)(size - count);
    return count;
}

static void shell_tx_start(void)
{
    uint32_t primask;
    uint16_t tail;
    uint16_t head;
    uint16_t size;

    primask = __get_PRIMASK();
    __disable_irq();

    if (s_tx_active != 0U) {
        if (primask == 0U) {
            __enable_irq();
        }
        return;
    }

    tail = s_tx_tail;
    head = s_tx_head;
    if (tail == head) {
        if (primask == 0U) {
            __enable_irq();
        }
        return;
    }

    size = (head > tail)
               ? (uint16_t)(head - tail)
               : (uint16_t)(SHELL_TX_RING_SIZE - tail);
    s_tx_dma_size = size;
    s_tx_active = 1U;

    if (HAL_UART_Transmit_DMA(&huart1, &s_tx_ring[tail], size) != HAL_OK) {
        s_tx_active = 0U;
    }

    if (primask == 0U) {
        __enable_irq();
    }
}

static uint16_t shell_sget(chry_readline_t *readline, void *data, uint16_t size)
{
    uint8_t *output = (uint8_t *)data;
    uint16_t count = 0U;
    (void)readline;

    if ((data == NULL) || (size == 0U)) {
        return 0U;
    }

    while (count < size) {
        uint16_t tail = s_ring_tail;
        uint8_t value;

        if (tail == s_ring_head) {
            break;
        }

        value = s_rx_ring[tail];
        s_ring_tail = (uint16_t)((tail + 1U) & SHELL_RX_RING_MASK);

        /* Collapse CRLF into a single newline so terminals sending "\r\n"
         * do not trigger two Enters in login/REPL, while standalone "\n" works. */
        if ((s_last_rx_was_cr != 0U) && (value == '\n')) {
            s_last_rx_was_cr = 0U;
            continue;
        }
        s_last_rx_was_cr = (value == '\r') ? 1U : 0U;

        output[count++] = value;
    }

    return count;
}

static void shell_rx_copy_range(uint16_t begin, uint16_t end)
{
    while (begin < end) {
        shell_rx_write_byte(s_dma_buffer[begin]);
        ++begin;
    }
}

static HAL_StatusTypeDef shell_start_rx(void)
{
    HAL_StatusTypeDef status;

    __HAL_UART_CLEAR_PEFLAG(&huart1);
    __HAL_UART_CLEAR_OREFLAG(&huart1);
    __HAL_UART_CLEAR_FEFLAG(&huart1);
    __HAL_UART_CLEAR_NEFLAG(&huart1);
    __HAL_UART_SEND_REQ(&huart1, UART_RXDATA_FLUSH_REQUEST);

    s_dma_last_position = 0U;
    status = HAL_UARTEx_ReceiveToIdle_DMA(&huart1, s_dma_buffer, SHELL_RX_DMA_SIZE);
    if (status == HAL_OK) {
        s_rx_restart_pending = 0U;
    }

    return status;
}

int Shell_Init(void)
{
    chry_shell_init_t init = { 0 };

    if (s_initialized != 0U) {
        return 0;
    }

    init.sput = shell_sput;
    init.sget = shell_sget;
    init.command_table_beg = &FSymTab$$Base;
    init.command_table_end = &FSymTab$$Limit;
    init.variable_table_beg = &VSymTab$$Base;
    init.variable_table_end = &VSymTab$$Limit;
    init.prompt_buffer = s_prompt_buffer;
    init.prompt_buffer_size = sizeof(s_prompt_buffer);
    init.history_buffer = s_history_buffer;
    init.history_buffer_size = sizeof(s_history_buffer);
    init.line_buffer = s_line_buffer;
    init.line_buffer_size = sizeof(s_line_buffer);
    init.uid = 0;
    init.host = "pres";
    init.user[0] = "root";
    init.hash[0] = SHELL_PASSWORD;

    if (chry_shell_init(&s_shell, &init) != 0) {
        return -1;
    }

    /* Keep CherrySH default auto_refresh = 1: readline redraws the prompt on each
     * new line and after TAB multi-candidate listing / Ctrl+C (goto restart). */
    s_shell_initialized = 1U;
    if (shell_start_rx() != HAL_OK) {
        s_rx_restart_pending = 1U;
    }
    s_initialized = 1U;

    return 0;
}

void Shell_Process(void)
{
    if (s_shell_initialized == 0U) {
        return;
    }

    shell_tx_start();

    if ((s_rx_restart_pending != 0U) && (shell_start_rx() != HAL_OK)) {
        return;
    }

    if (s_login_complete == 0U) {
        if (csh_login(&s_shell) != 0) {
            shell_tx_start();
            return;
        }
        s_login_complete = 1U;
    }

    chry_shell_task_exec(&s_shell);
    (void)chry_shell_task_repl(&s_shell);
    shell_tx_start();
}

int Shell_Printf(const char *format, ...)
{
    char buffer[CONFIG_CSH_PRINT_BUFFER_SIZE];
    va_list arguments;
    int length;
    uint16_t output_length;

    if ((s_shell_initialized == 0U) || (format == NULL)) {
        return -1;
    }

    va_start(arguments, format);
    length = vsnprintf(buffer, sizeof(buffer), format, arguments);
    va_end(arguments);

    if (length <= 0) {
        return length;
    }

    output_length = (length >= (int)sizeof(buffer))
                        ? (uint16_t)(sizeof(buffer) - 1U)
                        : (uint16_t)length;
    {
        uint16_t queued = shell_sput(&s_shell.rl, buffer, output_length);
        shell_tx_start();
        return (int)queued;
    }
}

uint32_t Shell_GetRxDropped(void)
{
    return s_rx_dropped;
}

uint32_t Shell_GetTxDropped(void)
{
    return s_tx_dropped;
}

void HAL_UART_TxCpltCallback(UART_HandleTypeDef *uart)
{
    if ((uart != &huart1) || (s_tx_active == 0U)) {
        return;
    }

    s_tx_tail = (uint16_t)((s_tx_tail + s_tx_dma_size) & SHELL_TX_RING_MASK);
    s_tx_active = 0U;
    shell_tx_start();
}

/*
 * Circular DMA + ReceiveToIdle:
 * - TC reports size == SHELL_RX_DMA_SIZE: always flush [last_pos..128) and wrap to 0
 *   (covers even the extreme case where HT was missed with last_pos == 0).
 * - HT / IDLE: normalize size >= 128 to 0 so an IDLE right after TC is a no-op,
 *   and copy [last_pos..pos) with wrap-around when pos < last_pos.
 */
void HAL_UARTEx_RxEventCallback(UART_HandleTypeDef *uart, uint16_t size)
{
    HAL_UART_RxEventTypeTypeDef event_type;
    uint16_t position;

    if ((uart != &huart1) || (s_shell_initialized == 0U)) {
        return;
    }

    event_type = HAL_UARTEx_GetRxEventType(uart);
    if ((size >= SHELL_RX_DMA_SIZE) && (event_type == HAL_UART_RXEVENT_TC)) {
        shell_rx_copy_range(s_dma_last_position, SHELL_RX_DMA_SIZE);
        s_dma_last_position = 0U;
        return;
    }

    position = (size >= SHELL_RX_DMA_SIZE) ? 0U : size;
    if (position != s_dma_last_position) {
        if (position > s_dma_last_position) {
            shell_rx_copy_range(s_dma_last_position, position);
        } else {
            shell_rx_copy_range(s_dma_last_position, SHELL_RX_DMA_SIZE);
            shell_rx_copy_range(0U, position);
        }
        s_dma_last_position = position;
    }
}

void HAL_UART_ErrorCallback(UART_HandleTypeDef *uart)
{
    if (uart != &huart1) {
        return;
    }

    __HAL_UART_CLEAR_OREFLAG(uart);
    __HAL_UART_CLEAR_FEFLAG(uart);
    __HAL_UART_CLEAR_NEFLAG(uart);

    if (((uart->ErrorCode & HAL_UART_ERROR_DMA) != 0U) &&
        (HAL_DMA_GetError(uart->hdmatx) != HAL_DMA_ERROR_NONE) &&
        (s_tx_active != 0U)) {
        s_tx_tail = (uint16_t)((s_tx_tail + s_tx_dma_size) & SHELL_TX_RING_MASK);
        s_tx_dropped += s_tx_dma_size;
        s_tx_active = 0U;
    }

    if (uart->RxState != HAL_UART_STATE_READY) {
        return;
    }

    s_rx_restart_pending = 1U;
}

static int shell_command_exit(int argc, char **argv)
{
    (void)argc;
    (void)argv;
    s_login_complete = 0U;
    return 0;
}
CSH_SCMD_EXPORT_ALIAS_FULL(
    shell_command_exit,
    exit,
    "log out of the terminal",
    "exit\r\n"
    "    - log out and require password login again\r\n");
