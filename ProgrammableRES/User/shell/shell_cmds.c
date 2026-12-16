/**
 * @file    shell_cmds.c
 * @brief   CherrySH 设备控制与产测诊断命令集（res/step/config/relay/save/load/factory/info/ec11）
 */
#include "csh.h"
#include "app_storage.h"
#include "crc.h"
#include "ec11.h"
#include "prog_res.h"
#include "shell_port.h"
#include "ui.h"
#include "usb_cdc_port.h"
#include "usb_proto.h"
#include "main.h"
#include <stdbool.h>
#include <stdint.h>
#include <string.h>

static chry_shell_t *shell_from_argv(int argc, char **argv)
{
    return (chry_shell_t *)(void *)argv[argc + 1];
}

static int shell_parse_milli_ohms(const char *text, bool allow_kilo, uint64_t *milli_ohms)
{
    uint64_t whole = 0U;
    uint32_t fraction = 0U;
    uint32_t fractional_digits = 0U;
    bool has_digit = false;
    bool has_decimal = false;
    bool kilo = false;

    if ((text == NULL) || (milli_ohms == NULL) || (*text == '\0')) {
        return -1;
    }

    while ((*text >= '0') && (*text <= '9')) {
        uint32_t digit = (uint32_t)(*text - '0');
        if (whole > ((UINT64_MAX - digit) / 10U)) {
            return -1;
        }
        whole = (whole * 10U) + digit;
        has_digit = true;
        ++text;
    }

    if (*text == '.') {
        has_decimal = true;
        ++text;
        while ((*text >= '0') && (*text <= '9')) {
            if (fractional_digits >= 3U) {
                return -1;
            }
            fraction = (fraction * 10U) + (uint32_t)(*text - '0');
            ++fractional_digits;
            has_digit = true;
            ++text;
        }
    }

    if (!has_digit || (has_decimal && (fractional_digits == 0U))) {
        return -1;
    }

    while (fractional_digits < 3U) {
        fraction *= 10U;
        ++fractional_digits;
    }

    if ((*text == 'k') || (*text == 'K')) {
        kilo = true;
        ++text;
    }

    if ((*text != '\0') || (kilo && !allow_kilo)) {
        return -1;
    }

    if (whole > ((UINT64_MAX - fraction) / 1000U)) {
        return -1;
    }
    *milli_ohms = (whole * 1000U) + fraction;

    if (kilo) {
        if (*milli_ohms > (UINT64_MAX / 1000U)) {
            return -1;
        }
        *milli_ohms *= 1000U;
    }

    return 0;
}

static int shell_parse_resistance(const char *text, uint32_t *ohms)
{
    uint64_t milli_ohms;

    if ((shell_parse_milli_ohms(text, true, &milli_ohms) != 0) ||
        (milli_ohms < ((uint64_t)PRES_MIN_OHM * 1000U)) ||
        (milli_ohms > ((uint64_t)PRES_MAX_OHM * 1000U))) {
        return -1;
    }

    *ohms = (uint32_t)(((milli_ohms + ((uint64_t)PRES_STEP_OHM * 500U)) /
                        ((uint64_t)PRES_STEP_OHM * 1000U)) * PRES_STEP_OHM);
    return 0;
}

static int shell_parse_delta(const char *text, int32_t *delta)
{
    bool negative = false;
    uint64_t milli_ohms;
    uint64_t magnitude;

    if ((*text == '+') || (*text == '-')) {
        negative = (*text == '-');
        ++text;
    }

    if (shell_parse_milli_ohms(text, true, &milli_ohms) != 0) {
        return -1;
    }

    magnitude = (milli_ohms + 500U) / 1000U;
    if ((!negative && (magnitude > (uint64_t)INT32_MAX)) ||
        (negative && (magnitude > ((uint64_t)INT32_MAX + 1U)))) {
        return -1;
    }

    if (negative) {
        *delta = (magnitude == ((uint64_t)INT32_MAX + 1U))
                     ? INT32_MIN
                     : -(int32_t)magnitude;
    } else {
        *delta = (int32_t)magnitude;
    }
    return 0;
}

static int shell_parse_unsigned(const char *text, uint32_t maximum, uint32_t *value)
{
    uint32_t result = 0U;

    if ((*text == '\0') || (value == NULL)) {
        return -1;
    }

    while ((*text >= '0') && (*text <= '9')) {
        uint32_t digit = (uint32_t)(*text - '0');
        if ((digit > maximum) || (result > ((maximum - digit) / 10U))) {
            return -1;
        }
        result = (result * 10U) + digit;
        ++text;
    }

    if (*text != '\0') {
        return -1;
    }

    *value = result;
    return 0;
}

static int shell_parse_control_word(const char *text, uint16_t *word)
{
    uint32_t value = 0U;
    uint8_t base = 10U;

    if ((text == NULL) || (word == NULL) || (*text == '\0')) {
        return -1;
    }

    if ((text[0] == '0') && ((text[1] == 'x') || (text[1] == 'X'))) {
        base = 16U;
        text += 2;
        if (*text == '\0') {
            return -1;
        }
    }

    while (*text != '\0') {
        uint32_t digit;
        char character = *text++;

        if ((character >= '0') && (character <= '9')) {
            digit = (uint32_t)(character - '0');
        } else if ((base == 16U) && (character >= 'a') && (character <= 'f')) {
            digit = (uint32_t)(character - 'a') + 10U;
        } else if ((base == 16U) && (character >= 'A') && (character <= 'F')) {
            digit = (uint32_t)(character - 'A') + 10U;
        } else {
            return -1;
        }

        if ((digit >= base) || (value > ((PRES_WORD_MASK - digit) / base))) {
            return -1;
        }
        value = (value * base) + digit;
    }

    *word = (uint16_t)value;
    return 0;
}

static bool shell_is_on(const char *text)
{
    return (strcmp(text, "on") == 0) || (strcmp(text, "ON") == 0) ||
           (strcmp(text, "1") == 0);
}

static bool shell_is_off(const char *text)
{
    return (strcmp(text, "off") == 0) || (strcmp(text, "OFF") == 0) ||
           (strcmp(text, "0") == 0);
}

static const char *shell_get_step_name(uint8_t step_idx)
{
    static const char *const step_names[4] = {
        "100 Ohm", "1 kOhm", "10 kOhm", "100 kOhm"
    };

    return (step_idx < 4U) ? step_names[step_idx] : "invalid";
}

static const char *shell_get_boot_name(uint8_t boot_mode)
{
    switch ((AppBootMode_t)boot_mode) {
    case APP_BOOT_LAST_SAVED:
        return "saved";
    case APP_BOOT_1K_OHM:
        return "1k";
    case APP_BOOT_500K_OHM:
        return "500k";
    default:
        return "invalid";
    }
}

static int shell_parse_step(const char *text, uint8_t *step_idx)
{
    if ((strcmp(text, "100") == 0) || (strcmp(text, "100ohm") == 0)) {
        *step_idx = 0U;
    } else if ((strcmp(text, "1k") == 0) || (strcmp(text, "1000") == 0)) {
        *step_idx = 1U;
    } else if ((strcmp(text, "10k") == 0) || (strcmp(text, "10000") == 0)) {
        *step_idx = 2U;
    } else if ((strcmp(text, "100k") == 0) || (strcmp(text, "100000") == 0)) {
        *step_idx = 3U;
    } else {
        return -1;
    }

    return 0;
}

static void shell_print_resistance(chry_shell_t *shell)
{
    uint16_t word = PRes_GetControlWord();
    csh_printf(shell, "%lu Ohm, code %u, control 0x%04X, %u/15 relays on\r\n",
               (unsigned long)PRes_GetOhm(), (unsigned)PRes_GetCode(),
               (unsigned)word, (unsigned)PRes_GetOnCount());
}

static int shell_command_res(int argc, char **argv)
{
    chry_shell_t *shell = shell_from_argv(argc, argv);
    uint32_t requested_ohms;
    uint32_t actual_ohms;

    if (argc == 1) {
        shell_print_resistance(shell);
        return 0;
    }

    if ((argc != 2) || (shell_parse_resistance(argv[1], &requested_ohms) != 0)) {
        csh_printf(shell, "usage: res [100..500000 Ohm, with optional k suffix]\r\n");
        return -1;
    }

    actual_ohms = requested_ohms;
    if (!PRes_SetOhm(actual_ohms)) {
        csh_printf(shell, "failed to set resistance\r\n");
        return -1;
    }
    UI_NotifyResistanceChanged();
    UsbProto_NotifyResChanged(USB_PROTO_SRC_SHELL);
    csh_printf(shell, "resistance set to %lu Ohm\r\n", (unsigned long)actual_ohms);
    return 0;
}

static int shell_command_step(int argc, char **argv)
{
    chry_shell_t *shell = shell_from_argv(argc, argv);
    int32_t delta;

    if ((argc != 2) || (shell_parse_delta(argv[1], &delta) != 0)) {
        csh_printf(shell, "usage: step <signed Ohm delta, with optional k suffix>\r\n");
        return -1;
    }

    csh_printf(shell, "resistance set to %lu Ohm\r\n",
               (unsigned long)PRes_StepOhm(delta));
    UI_NotifyResistanceChanged();
    UsbProto_NotifyResChanged(USB_PROTO_SRC_SHELL);
    return 0;
}

static int shell_command_config(int argc, char **argv)
{
    chry_shell_t *shell = shell_from_argv(argc, argv);
    AppConfig_t configuration;

    UI_GetConfig(&configuration);
    if (argc == 1) {
        csh_printf(shell, "step=%s, boot=%s, invert=%s\r\n",
                   shell_get_step_name(configuration.step_idx),
                   shell_get_boot_name(configuration.boot_mode),
                   (configuration.invert_color != 0U) ? "on" : "off");
        csh_printf(shell, "use 'config step <100|1k|10k|100k>', 'config boot <saved|1k|500k>' or 'config invert <on|off>'\r\n");
        return 0;
    }

    if ((argc == 3) && (strcmp(argv[1], "step") == 0)) {
        if (shell_parse_step(argv[2], &configuration.step_idx) != 0) {
            csh_printf(shell, "usage: config step <100|1k|10k|100k>\r\n");
            return -1;
        }
    } else if ((argc == 3) && (strcmp(argv[1], "boot") == 0)) {
        if (strcmp(argv[2], "saved") == 0) {
            configuration.boot_mode = (uint8_t)APP_BOOT_LAST_SAVED;
        } else if (strcmp(argv[2], "1k") == 0) {
            configuration.boot_mode = (uint8_t)APP_BOOT_1K_OHM;
        } else if (strcmp(argv[2], "500k") == 0) {
            configuration.boot_mode = (uint8_t)APP_BOOT_500K_OHM;
        } else {
            csh_printf(shell, "usage: config boot <saved|1k|500k>\r\n");
            return -1;
        }
    } else if ((argc == 3) && (strcmp(argv[1], "invert") == 0)) {
        if (shell_is_on(argv[2])) {
            configuration.invert_color = 1U;
        } else if (shell_is_off(argv[2])) {
            configuration.invert_color = 0U;
        } else {
            csh_printf(shell, "usage: config invert <on|off>\r\n");
            return -1;
        }
    } else {
        csh_printf(shell, "usage: config [step <100|1k|10k|100k> | boot <saved|1k|500k> | invert <on|off>]\r\n");
        return -1;
    }

    if (!UI_ApplyConfig(&configuration)) {
        csh_printf(shell, "failed to apply configuration\r\n");
        return -1;
    }

    csh_printf(shell, "configuration updated in RAM. Use 'save' to persist it.\r\n");
    return 0;
}

static void shell_print_relays(chry_shell_t *shell)
{
    uint16_t word = PRes_GetControlWord();
    csh_printf(shell, "control 0x%04X, resistance %lu Ohm (%u/15 on)\r\n",
               (unsigned)word, (unsigned long)PRes_GetOhm(),
               (unsigned)PRes_GetOnCount());

    for (uint8_t relay = 1U; relay <= PRES_RELAY_COUNT; ++relay) {
        bool line_end = ((relay % 4U) == 0U) || (relay == PRES_RELAY_COUNT);
        csh_printf(shell, "RLY%-2u=%-3s%s", (unsigned)relay,
                   PRes_IsRelayOn(relay) ? "on" : "off",
                   line_end ? "\r\n" : "  ");
    }
}

static int shell_command_relay(int argc, char **argv)
{
    chry_shell_t *shell = shell_from_argv(argc, argv);
    uint16_t word;

    if (argc == 1) {
        shell_print_relays(shell);
        return 0;
    }

    if ((argc == 2) && (shell_parse_control_word(argv[1], &word) == 0)) {
        PRes_SetControlWord(word);
    } else if (argc == 3) {
        uint32_t relay;

        if ((shell_parse_unsigned(argv[1], PRES_RELAY_COUNT, &relay) != 0) ||
            (relay == 0U) || ((!shell_is_on(argv[2])) && (!shell_is_off(argv[2])))) {
            csh_printf(shell, "usage: relay [0..0x7FFF | <1..15> on|off]\r\n");
            return -1;
        }

        word = PRes_GetControlWord();
        if (shell_is_on(argv[2])) {
            word |= (uint16_t)(1U << (relay - 1U));
        } else {
            word &= (uint16_t)~(uint16_t)(1U << (relay - 1U));
        }
        PRes_SetControlWord(word);
    } else {
        csh_printf(shell, "usage: relay [0..0x7FFF | <1..15> on|off]\r\n");
        return -1;
    }

    UI_NotifyResistanceChanged();
    UsbProto_NotifyResChanged(USB_PROTO_SRC_SHELL);
    shell_print_relays(shell);
    return 0;
}

static int shell_command_save(int argc, char **argv)
{
    chry_shell_t *shell = shell_from_argv(argc, argv);
    AppConfig_t configuration;

    if (argc != 1) {
        csh_printf(shell, "usage: save\r\n");
        return -1;
    }

    UI_GetConfig(&configuration);
    configuration.saved_ohm = PRes_GetOhm();
    if (!AppStorage_Save(&configuration)) {
        csh_printf(shell, "failed to save configuration to Flash\r\n");
        return -1;
    }
    (void)UI_ApplyConfig(&configuration);

    csh_printf(shell, "saved %lu Ohm to Flash\r\n",
               (unsigned long)configuration.saved_ohm);
    return 0;
}

static int shell_command_load(int argc, char **argv)
{
    chry_shell_t *shell = shell_from_argv(argc, argv);
    AppConfig_t configuration;
    bool loaded;

    if (argc != 1) {
        csh_printf(shell, "usage: load\r\n");
        return -1;
    }

    loaded = AppStorage_Load(&configuration);
    if (!UI_ApplyConfig(&configuration) || !PRes_SetOhm(configuration.saved_ohm)) {
        csh_printf(shell, "failed to apply stored configuration\r\n");
        return -1;
    }

    UI_NotifyResistanceChanged();
    UsbProto_NotifyResChanged(USB_PROTO_SRC_SHELL);
    if (loaded) {
        csh_printf(shell, "loaded %lu Ohm from Flash\r\n",
                   (unsigned long)PRes_GetOhm());
    } else {
        csh_printf(shell, "no valid saved configuration, applied 1000 Ohm defaults\r\n");
    }
    return 0;
}

static int shell_command_factory(int argc, char **argv)
{
    chry_shell_t *shell = shell_from_argv(argc, argv);
    AppConfig_t configuration;
    bool applied;
    bool saved;

    if (argc != 1) {
        csh_printf(shell, "usage: factory\r\n");
        return -1;
    }

    AppStorage_GetDefault(&configuration);
    applied = UI_ApplyConfig(&configuration);
    if (applied) {
        applied = PRes_SetOhm(configuration.saved_ohm);
    }
    if (!applied) {
        csh_printf(shell, "failed to apply factory configuration\r\n");
        return -1;
    }

    UI_NotifyResistanceChanged();
    UsbProto_NotifyResChanged(USB_PROTO_SRC_SHELL);
    saved = AppStorage_Save(&configuration);
    if (!saved) {
        csh_printf(shell, "applied 1000 Ohm factory defaults, but Flash save failed\r\n");
        return -1;
    }

    csh_printf(shell, "restored and saved 1000 Ohm factory defaults\r\n");
    return 0;
}

static uint16_t shell_crc16_self_test(void)
{
    static const uint32_t test_data[3] = {
        0x34333231UL, 0x38373635UL, 0x00000039UL
    };

    return (uint16_t)HAL_CRC_Calculate(&hcrc, (uint32_t *)(void *)test_data, 9U);
}

static int shell_command_info(int argc, char **argv)
{
    chry_shell_t *shell = shell_from_argv(argc, argv);
    uint32_t crc = (uint32_t)shell_crc16_self_test();
    bool dual_bank = ((FLASH->OPTR & FLASH_OPTR_DBANK) != 0U);

    if (argc != 1) {
        csh_printf(shell, "usage: info\r\n");
        return -1;
    }

    csh_printf(shell, "SYSCLK %lu MHz\r\n", (unsigned long)(HAL_RCC_GetSysClockFreq() / 1000000U));
    csh_printf(shell, "Flash DBANK=%u (%s), user data page 0x%08lX\r\n",
               dual_bank ? 1U : 0U, dual_bank ? "dual-bank" : "single-bank",
               (unsigned long)(dual_bank ? 0x0801F800UL : 0x0801F000UL));
    csh_printf(shell, "resistance %lu Ohm, code %u, control 0x%04X, %u/15 relays on\r\n",
               (unsigned long)PRes_GetOhm(), (unsigned)PRes_GetCode(),
               (unsigned)PRes_GetControlWord(), (unsigned)PRes_GetOnCount());
    csh_printf(shell, "CRC-16/MODBUS self-test: 0x%04lX (%s)\r\n",
               (unsigned long)crc, (crc == 0x4B37U) ? "PASS" : "FAIL");
    csh_printf(shell, "USART RX ring dropped %lu byte(s)\r\n",
               (unsigned long)Shell_GetRxDropped());
    csh_printf(shell, "USART TX queue dropped %lu byte(s)\r\n",
               (unsigned long)Shell_GetTxDropped());
    {
        UsbCdc_Stats_t usb_stats;
        UsbCdc_GetStats(&usb_stats);
        csh_printf(shell, "USB CDC: cfg=%u, dtr=%u, rx=%lu (drop %lu), tx=%lu (drop %lu)\r\n",
                   usb_stats.configured ? 1U : 0U,
                   usb_stats.dtr_active ? 1U : 0U,
                   (unsigned long)usb_stats.rx_bytes,
                   (unsigned long)usb_stats.rx_dropped,
                   (unsigned long)usb_stats.tx_bytes,
                   (unsigned long)usb_stats.tx_dropped);
    }
    return (crc == 0x4B37U) ? 0 : -1;
}

static int shell_command_ec11(int argc, char **argv)
{
    chry_shell_t *shell = shell_from_argv(argc, argv);
    EC11_DebugInfo_t dbg;

    if (argc != 1) {
        csh_printf(shell, "usage: ec11\r\n");
        return -1;
    }

    EC11_GetDebugInfo(&dbg);
    csh_printf(shell, "EC11 PA0(A)=%u PA1(B)=%u PA2(KEY)=%u | irqA=%lu irqB=%lu err=%lu | acc=%d pos=%ld\r\n",
               (unsigned)dbg.pin_a, (unsigned)dbg.pin_b, (unsigned)dbg.pin_key,
               (unsigned long)dbg.irq_a_cnt, (unsigned long)dbg.irq_b_cnt,
               (unsigned long)dbg.invalid_cnt, (int)dbg.step_acc, (long)dbg.position);
    return 0;
}

CSH_CMD_EXPORT_ALIAS_FULL(shell_command_res, res, "query or set resistance", "res\r\n"
    "    - show resistance, control word and relay count\r\n"
    "res <ohms>[k]\r\n"
    "    - set 100..500000 Ohm, rounded to the nearest 100 Ohm\r\n"
    "    - example: res 10000 or res 25.5k\r\n");
CSH_CMD_EXPORT_ALIAS_FULL(shell_command_step, step, "adjust resistance", "step <signed Ohm delta>[k]\r\n"
    "    - add or subtract a resistance, clamping to 100..500000 Ohm\r\n"
    "    - example: step 1000 or step -500\r\n");
CSH_CMD_EXPORT_ALIAS_FULL(shell_command_config, config, "view or change runtime settings", "config\r\n"
    "    - show step, boot mode, and display inversion\r\n"
    "config step <100|1k|10k|100k>\r\n"
    "    - choose the EC11 adjustment step\r\n"
    "config boot <saved|1k|500k>\r\n"
    "    - choose the resistance applied at startup\r\n"
    "config invert <on|off>\r\n"
    "    - change ST7735 color inversion\r\n"
    "    - use save to persist changed settings\r\n");
CSH_CMD_EXPORT_ALIAS_FULL(shell_command_relay, relay, "inspect or drive the relays", "relay\r\n"
    "    - list RLY1..RLY15 states\r\n"
    "relay <control word>\r\n"
    "    - set the 15-bit control word (decimal or hexadecimal)\r\n"
    "relay <1..15> on|off\r\n"
    "    - toggle one relay and report the resulting resistance\r\n");
CSH_CMD_EXPORT_ALIAS_FULL(shell_command_save, save, "save settings to Flash", "save\r\n"
    "    - save the current resistance and UI settings\r\n");
CSH_CMD_EXPORT_ALIAS_FULL(shell_command_load, load, "load settings from Flash", "load\r\n"
    "    - restore saved resistance and UI settings; apply factory defaults if Flash is blank\r\n");
CSH_CMD_EXPORT_ALIAS_FULL(shell_command_factory, factory, "restore factory defaults", "factory\r\n"
    "    - apply and save the factory 1000 Ohm configuration\r\n");
CSH_CMD_EXPORT_ALIAS_FULL(shell_command_info, info, "show device status", "info\r\n"
    "    - show SYSCLK, Flash bank layout, resistance, relay state and CRC-16/MODBUS self-test\r\n");
CSH_CMD_EXPORT_ALIAS_FULL(shell_command_ec11, ec11, "inspect EC11 pins and EXTI counters", "ec11\r\n"
    "    - show PA0(A)/PA1(B)/PA2(KEY) levels, EXTI interrupt counts and decoded position\r\n");

