/**
 * @file    usb_proto.c
 * @brief   上位机二进制通信协议解析、指令分派与主动状态上报实现
 */
#include "usb_proto.h"
#include "app_storage.h"
#include "crc.h"
#include "main.h"
#include "prog_res.h"
#include "shell_port.h"
#include "ui.h"
#include "usb_cdc_port.h"
#include <string.h>

/* 整帧最大长度: SOF(2) + HDR(6) + PAYLOAD(240) + CRC16(2) = 250 */
#define USB_PROTO_HDR_LEN        6U
#define USB_PROTO_CRC_LEN        2U
#define USB_PROTO_MAX_FRAME_LEN  (2U + USB_PROTO_HDR_LEN + USB_PROTO_MAX_PAYLOAD + USB_PROTO_CRC_LEN)

#define APP_FLASH_ADDR_DBANK1    0x0801F800UL
#define APP_FLASH_ADDR_DBANK0    0x0801F000UL

typedef enum {
    PARSE_WAIT_SOF0 = 0U,
    PARSE_WAIT_SOF1,
    PARSE_RECV_HDR,
    PARSE_RECV_BODY
} ProtoParseState_t;

static ProtoParseState_t s_state = PARSE_WAIT_SOF0;
static uint8_t  s_rx_buf[USB_PROTO_HDR_LEN + USB_PROTO_MAX_PAYLOAD + USB_PROTO_CRC_LEN];
static uint16_t s_rx_pos = 0U;
static uint16_t s_rx_expected = 0U;
static uint32_t s_last_byte_tick = 0U;

static uint8_t  s_tx_buf[USB_PROTO_MAX_FRAME_LEN];
static uint8_t  s_event_mask = 0U;
static uint8_t  s_event_seq = 0U;
static bool     s_initialized = false;

/* ==========================================================================
 * 小端字节序读写与硬件 CRC-16/MODBUS 校验
 * ========================================================================== */
static uint16_t read_u16_le(const uint8_t *p)
{
    return (uint16_t)((uint16_t)p[0] | ((uint16_t)p[1] << 8U));
}

static uint32_t read_u32_le(const uint8_t *p)
{
    return ((uint32_t)p[0]) |
           ((uint32_t)p[1] << 8U) |
           ((uint32_t)p[2] << 16U) |
           ((uint32_t)p[3] << 24U);
}

static void write_u16_le(uint8_t *p, uint16_t v)
{
    p[0] = (uint8_t)(v & 0xFFU);
    p[1] = (uint8_t)((v >> 8U) & 0xFFU);
}

static void write_u32_le(uint8_t *p, uint32_t v)
{
    p[0] = (uint8_t)(v & 0xFFU);
    p[1] = (uint8_t)((v >> 8U) & 0xFFU);
    p[2] = (uint8_t)((v >> 16U) & 0xFFU);
    p[3] = (uint8_t)((v >> 24U) & 0xFFU);
}

static uint16_t proto_crc16(const uint8_t *data, uint16_t len)
{
    /* hcrc 已在 CubeMX 配置为标准 CRC-16/MODBUS (InputDataFormat = BYTES) */
    return (uint16_t)HAL_CRC_Calculate(&hcrc, (uint32_t *)(const void *)data, len);
}

/* ==========================================================================
 * 统一组帧发送
 * ========================================================================== */
static void proto_send_frame(uint8_t seq, uint8_t type, uint8_t cmd,
                             const uint8_t *payload, uint16_t payload_len)
{
    if (payload_len > USB_PROTO_MAX_PAYLOAD) {
        return;
    }

    s_tx_buf[0] = USB_PROTO_SOF0;
    s_tx_buf[1] = USB_PROTO_SOF1;
    s_tx_buf[2] = USB_PROTO_VER;
    s_tx_buf[3] = seq;
    s_tx_buf[4] = type;
    s_tx_buf[5] = cmd;
    write_u16_le(&s_tx_buf[6], payload_len);

    if ((payload != NULL) && (payload_len > 0U)) {
        memcpy(&s_tx_buf[8], payload, payload_len);
    }

    uint16_t crc = proto_crc16(&s_tx_buf[2], (uint16_t)(USB_PROTO_HDR_LEN + payload_len));
    write_u16_le(&s_tx_buf[8U + payload_len], crc);

    (void)UsbCdc_Write(s_tx_buf, (uint16_t)(10U + payload_len));
}

static void proto_send_error(uint8_t seq, uint8_t cmd, uint8_t status)
{
    uint8_t payload[1] = { status };
    proto_send_frame(seq, USB_PROTO_TYPE_RESP, cmd, payload, 1U);
}

/* 构造 10 字节统一阻值状态应答体: status(1) + ohm(4) + code(2) + word(2) + on_count(1) */
static void proto_send_res_state(uint8_t seq, uint8_t cmd)
{
    uint8_t payload[10];
    payload[0] = USB_PROTO_OK;
    write_u32_le(&payload[1], PRes_GetOhm());
    write_u16_le(&payload[5], PRes_GetCode());
    write_u16_le(&payload[7], PRes_GetControlWord());
    payload[9] = PRes_GetOnCount();
    proto_send_frame(seq, USB_PROTO_TYPE_RESP, cmd, payload, (uint16_t)sizeof(payload));
}

/* 构造 9 字节统一配置结构体应答体 */
static void proto_send_config(uint8_t seq, uint8_t cmd, const AppConfig_t *cfg, bool flash_valid)
{
    uint8_t payload[9];
    payload[0] = USB_PROTO_OK;
    payload[1] = cfg->step_idx;
    payload[2] = cfg->boot_mode;
    payload[3] = cfg->invert_color;
    write_u32_le(&payload[4], cfg->saved_ohm);
    payload[8] = flash_valid ? 1U : 0U;
    proto_send_frame(seq, USB_PROTO_TYPE_RESP, cmd, payload, (uint16_t)sizeof(payload));
}

/* ==========================================================================
 * 16 条协议命令分发
 * ========================================================================== */
static void proto_dispatch(uint8_t ver, uint8_t seq, uint8_t type, uint8_t cmd,
                           const uint8_t *payload, uint16_t len)
{
    if (type != USB_PROTO_TYPE_REQ) {
        return;
    }

    if (ver != USB_PROTO_VER) {
        proto_send_error(seq, cmd, USB_PROTO_ERR_UNSUPPORTED_VER);
        return;
    }

    switch (cmd) {
    /* -------------------- 系统与诊断 -------------------- */
    case USB_PROTO_CMD_PING: {
        if (len != 0U) {
            proto_send_error(seq, cmd, USB_PROTO_ERR_BAD_LEN);
            return;
        }
        uint8_t ok = USB_PROTO_OK;
        proto_send_frame(seq, USB_PROTO_TYPE_RESP, cmd, &ok, 1U);
        break;
    }

    case USB_PROTO_CMD_GET_DEV_INFO: {
        static const char k_model[15] = "ProgrammableRES";
        if (len != 0U) {
            proto_send_error(seq, cmd, USB_PROTO_ERR_BAD_LEN);
            return;
        }
        uint8_t resp[46];
        memset(resp, 0, sizeof(resp));
        resp[0] = USB_PROTO_OK;
        resp[1] = USB_PROTO_VER;
        resp[2] = 0U;
        resp[3] = USB_PROTO_FW_MAJOR;
        resp[4] = USB_PROTO_FW_MINOR;
        resp[5] = USB_PROTO_FW_PATCH;
        write_u32_le(&resp[6],  HAL_GetUIDw0());
        write_u32_le(&resp[10], HAL_GetUIDw1());
        write_u32_le(&resp[14], HAL_GetUIDw2());
        write_u32_le(&resp[18], PRES_MIN_OHM);
        write_u32_le(&resp[22], PRES_MAX_OHM);
        write_u32_le(&resp[26], PRES_STEP_OHM);
        resp[30] = PRES_RELAY_COUNT;
        memcpy(&resp[31], k_model, sizeof(k_model));
        proto_send_frame(seq, USB_PROTO_TYPE_RESP, cmd, resp, (uint16_t)sizeof(resp));
        break;
    }

    case USB_PROTO_CMD_GET_SYS_STATUS: {
        static const uint8_t k_selftest_vec[9] = { '1','2','3','4','5','6','7','8','9' };
        if (len != 0U) {
            proto_send_error(seq, cmd, USB_PROTO_ERR_BAD_LEN);
            return;
        }
        UsbCdc_Stats_t usb_stats;
        UsbCdc_GetStats(&usb_stats);
        bool dual_bank = ((FLASH->OPTR & FLASH_OPTR_DBANK) != 0U);
        uint32_t storage_addr = dual_bank ? APP_FLASH_ADDR_DBANK1 : APP_FLASH_ADDR_DBANK0;
        uint16_t crc_check = proto_crc16(k_selftest_vec, (uint16_t)sizeof(k_selftest_vec));

        uint8_t resp[38];
        resp[0] = USB_PROTO_OK;
        write_u32_le(&resp[1],  HAL_GetTick());
        write_u32_le(&resp[5],  HAL_RCC_GetSysClockFreq());
        resp[9] = dual_bank ? 1U : 0U;
        write_u32_le(&resp[10], storage_addr);
        write_u16_le(&resp[14], crc_check);
        resp[16] = UI_IsPanelLocked() ? 1U : 0U;
        resp[17] = s_event_mask;
        write_u32_le(&resp[18], usb_stats.rx_bytes);
        write_u32_le(&resp[22], usb_stats.tx_bytes);
        write_u32_le(&resp[26], usb_stats.rx_dropped);
        write_u32_le(&resp[30], usb_stats.tx_dropped);
        write_u32_le(&resp[34], Shell_GetRxDropped());
        proto_send_frame(seq, USB_PROTO_TYPE_RESP, cmd, resp, (uint16_t)sizeof(resp));
        break;
    }

    /* -------------------- 阻值控制 -------------------- */
    case USB_PROTO_CMD_GET_RES:
        if (len != 0U) {
            proto_send_error(seq, cmd, USB_PROTO_ERR_BAD_LEN);
            return;
        }
        proto_send_res_state(seq, cmd);
        break;

    case USB_PROTO_CMD_SET_RES: {
        if (len != 4U) {
            proto_send_error(seq, cmd, USB_PROTO_ERR_BAD_LEN);
            return;
        }
        uint32_t target = read_u32_le(payload);
        if ((target < PRES_MIN_OHM) || (target > PRES_MAX_OHM)) {
            proto_send_error(seq, cmd, USB_PROTO_ERR_PARAM_RANGE);
            return;
        }
        if ((target % PRES_STEP_OHM) != 0U) {
            proto_send_error(seq, cmd, USB_PROTO_ERR_STEP_ALIGN);
            return;
        }
        (void)PRes_SetOhm(target);
        UI_NotifyResistanceChanged();
        proto_send_res_state(seq, cmd);
        break;
    }

    case USB_PROTO_CMD_STEP_RES: {
        if (len != 4U) {
            proto_send_error(seq, cmd, USB_PROTO_ERR_BAD_LEN);
            return;
        }
        int32_t delta = (int32_t)read_u32_le(payload);
        (void)PRes_StepOhm(delta);
        UI_NotifyResistanceChanged();
        proto_send_res_state(seq, cmd);
        break;
    }

    case USB_PROTO_CMD_SET_CODE: {
        if (len != 2U) {
            proto_send_error(seq, cmd, USB_PROTO_ERR_BAD_LEN);
            return;
        }
        uint16_t code = read_u16_le(payload);
        if (code > PRES_MAX_CODE) {
            proto_send_error(seq, cmd, USB_PROTO_ERR_PARAM_RANGE);
            return;
        }
        (void)PRes_SetCode(code);
        UI_NotifyResistanceChanged();
        proto_send_res_state(seq, cmd);
        break;
    }

    /* -------------------- 继电器底层 -------------------- */
    case USB_PROTO_CMD_GET_RELAYS:
        if (len != 0U) {
            proto_send_error(seq, cmd, USB_PROTO_ERR_BAD_LEN);
            return;
        }
        proto_send_res_state(seq, cmd);
        break;

    case USB_PROTO_CMD_SET_RELAY_WORD: {
        if (len != 2U) {
            proto_send_error(seq, cmd, USB_PROTO_ERR_BAD_LEN);
            return;
        }
        uint16_t word = read_u16_le(payload);
        if ((word & (uint16_t)(~PRES_WORD_MASK)) != 0U) {
            proto_send_error(seq, cmd, USB_PROTO_ERR_PARAM_RANGE);
            return;
        }
        PRes_SetControlWord(word);
        UI_NotifyResistanceChanged();
        proto_send_res_state(seq, cmd);
        break;
    }

    case USB_PROTO_CMD_SET_RELAY_ONE: {
        if (len != 2U) {
            proto_send_error(seq, cmd, USB_PROTO_ERR_BAD_LEN);
            return;
        }
        uint8_t idx = payload[0];
        uint8_t state = payload[1];
        if ((idx < 1U) || (idx > PRES_RELAY_COUNT) || (state > 1U)) {
            proto_send_error(seq, cmd, USB_PROTO_ERR_PARAM_RANGE);
            return;
        }
        uint16_t word = PRes_GetControlWord();
        uint16_t bit = (uint16_t)(1U << (idx - 1U));
        if (state != 0U) {
            word |= bit;
        } else {
            word &= (uint16_t)(~bit);
        }
        PRes_SetControlWord(word);
        UI_NotifyResistanceChanged();
        proto_send_res_state(seq, cmd);
        break;
    }

    /* -------------------- 配置与 Flash 存储 -------------------- */
    case USB_PROTO_CMD_GET_CONFIG: {
        if (len != 0U) {
            proto_send_error(seq, cmd, USB_PROTO_ERR_BAD_LEN);
            return;
        }
        AppConfig_t ram_cfg;
        AppConfig_t flash_cfg;
        UI_GetConfig(&ram_cfg);
        bool flash_valid = AppStorage_Load(&flash_cfg);
        proto_send_config(seq, cmd, &ram_cfg, flash_valid);
        break;
    }

    case USB_PROTO_CMD_SET_CONFIG: {
        if (len != 4U) {
            proto_send_error(seq, cmd, USB_PROTO_ERR_BAD_LEN);
            return;
        }
        uint8_t step_idx     = payload[0];
        uint8_t boot_mode    = payload[1];
        uint8_t invert_color = payload[2];
        uint8_t persist      = payload[3];

        if (((step_idx != 0xFFU) && (step_idx > 3U)) ||
            ((boot_mode != 0xFFU) && (boot_mode > (uint8_t)APP_BOOT_500K_OHM)) ||
            ((invert_color != 0xFFU) && (invert_color > 1U)) ||
            (persist > 1U)) {
            proto_send_error(seq, cmd, USB_PROTO_ERR_PARAM_RANGE);
            return;
        }

        AppConfig_t cfg;
        UI_GetConfig(&cfg);
        if (step_idx != 0xFFU) {
            cfg.step_idx = step_idx;
        }
        if (boot_mode != 0xFFU) {
            cfg.boot_mode = boot_mode;
        }
        if (invert_color != 0xFFU) {
            cfg.invert_color = invert_color;
        }

        if (!UI_ApplyConfig(&cfg)) {
            proto_send_error(seq, cmd, USB_PROTO_ERR_PARAM_RANGE);
            return;
        }

        bool flash_valid = false;
        if (persist != 0U) {
            cfg.saved_ohm = PRes_GetOhm();
            if (!AppStorage_Save(&cfg)) {
                proto_send_error(seq, cmd, USB_PROTO_ERR_FLASH_FAIL);
                return;
            }
            (void)UI_ApplyConfig(&cfg);
            flash_valid = true;
        } else {
            AppConfig_t tmp;
            flash_valid = AppStorage_Load(&tmp);
        }
        proto_send_config(seq, cmd, &cfg, flash_valid);
        break;
    }

    case USB_PROTO_CMD_FLASH_SAVE: {
        if (len != 0U) {
            proto_send_error(seq, cmd, USB_PROTO_ERR_BAD_LEN);
            return;
        }
        AppConfig_t cfg;
        UI_GetConfig(&cfg);
        cfg.saved_ohm = PRes_GetOhm();
        if (!AppStorage_Save(&cfg)) {
            proto_send_error(seq, cmd, USB_PROTO_ERR_FLASH_FAIL);
            return;
        }
        (void)UI_ApplyConfig(&cfg);

        uint8_t resp[5];
        resp[0] = USB_PROTO_OK;
        write_u32_le(&resp[1], cfg.saved_ohm);
        proto_send_frame(seq, USB_PROTO_TYPE_RESP, cmd, resp, (uint16_t)sizeof(resp));
        break;
    }

    case USB_PROTO_CMD_FLASH_LOAD: {
        if (len != 0U) {
            proto_send_error(seq, cmd, USB_PROTO_ERR_BAD_LEN);
            return;
        }
        AppConfig_t cfg;
        bool flash_valid = AppStorage_Load(&cfg);
        (void)UI_ApplyConfig(&cfg);
        (void)PRes_SetOhm(cfg.saved_ohm);
        UI_NotifyResistanceChanged();
        proto_send_config(seq, cmd, &cfg, flash_valid);
        break;
    }

    case USB_PROTO_CMD_FACTORY_RESET: {
        if (len != 0U) {
            proto_send_error(seq, cmd, USB_PROTO_ERR_BAD_LEN);
            return;
        }
        AppConfig_t cfg;
        AppStorage_GetDefault(&cfg);
        (void)UI_ApplyConfig(&cfg);
        (void)PRes_SetOhm(cfg.saved_ohm);
        UI_NotifyResistanceChanged();
        if (!AppStorage_Save(&cfg)) {
            proto_send_error(seq, cmd, USB_PROTO_ERR_FLASH_FAIL);
            return;
        }
        proto_send_config(seq, cmd, &cfg, true);
        break;
    }

    /* -------------------- 前面板锁定与事件 -------------------- */
    case USB_PROTO_CMD_SET_PANEL_LOCK: {
        if (len != 1U) {
            proto_send_error(seq, cmd, USB_PROTO_ERR_BAD_LEN);
            return;
        }
        if (payload[0] > 1U) {
            proto_send_error(seq, cmd, USB_PROTO_ERR_PARAM_RANGE);
            return;
        }
        UI_SetPanelLock(payload[0] != 0U);
        uint8_t resp[2] = { USB_PROTO_OK, payload[0] };
        proto_send_frame(seq, USB_PROTO_TYPE_RESP, cmd, resp, 2U);
        break;
    }

    case USB_PROTO_CMD_SET_EVENT_MASK: {
        if (len != 1U) {
            proto_send_error(seq, cmd, USB_PROTO_ERR_BAD_LEN);
            return;
        }
        s_event_mask = payload[0] & USB_PROTO_EVENT_MASK_RES;
        uint8_t resp[2] = { USB_PROTO_OK, s_event_mask };
        proto_send_frame(seq, USB_PROTO_TYPE_RESP, cmd, resp, 2U);
        break;
    }

    default:
        proto_send_error(seq, cmd, USB_PROTO_ERR_UNKNOWN_CMD);
        break;
    }
}

/* ==========================================================================
 * 逐字节流式状态机
 * ========================================================================== */
static void proto_feed_byte(uint8_t byte, uint32_t now)
{
    s_last_byte_tick = now;

    switch (s_state) {
    case PARSE_WAIT_SOF0:
        if (byte == USB_PROTO_SOF0) {
            s_state = PARSE_WAIT_SOF1;
        }
        break;

    case PARSE_WAIT_SOF1:
        if (byte == USB_PROTO_SOF1) {
            s_rx_pos = 0U;
            s_state = PARSE_RECV_HDR;
        } else if (byte != USB_PROTO_SOF0) {
            s_state = PARSE_WAIT_SOF0;
        }
        break;

    case PARSE_RECV_HDR:
        s_rx_buf[s_rx_pos++] = byte;
        if (s_rx_pos >= USB_PROTO_HDR_LEN) {
            uint16_t payload_len = read_u16_le(&s_rx_buf[4]);
            if (payload_len > USB_PROTO_MAX_PAYLOAD) {
                /* 长度非法：按协议返回 BAD_LEN（若为合法请求头）并重同步 */
                if ((s_rx_buf[0] == USB_PROTO_VER) && (s_rx_buf[2] == USB_PROTO_TYPE_REQ)) {
                    proto_send_error(s_rx_buf[1], s_rx_buf[3], USB_PROTO_ERR_BAD_LEN);
                }
                s_state = PARSE_WAIT_SOF0;
            } else {
                s_rx_expected = (uint16_t)(USB_PROTO_HDR_LEN + payload_len + USB_PROTO_CRC_LEN);
                s_state = PARSE_RECV_BODY;
            }
        }
        break;

    case PARSE_RECV_BODY:
        s_rx_buf[s_rx_pos++] = byte;
        if (s_rx_pos >= s_rx_expected) {
            uint16_t payload_len = (uint16_t)(s_rx_expected - USB_PROTO_HDR_LEN - USB_PROTO_CRC_LEN);
            uint16_t calc_crc = proto_crc16(s_rx_buf, (uint16_t)(USB_PROTO_HDR_LEN + payload_len));
            uint16_t rx_crc   = read_u16_le(&s_rx_buf[USB_PROTO_HDR_LEN + payload_len]);

            uint8_t ver  = s_rx_buf[0];
            uint8_t seq  = s_rx_buf[1];
            uint8_t type = s_rx_buf[2];
            uint8_t cmd  = s_rx_buf[3];

            s_state = PARSE_WAIT_SOF0;
            s_rx_pos = 0U;

            if (calc_crc != rx_crc) {
                if (type == USB_PROTO_TYPE_REQ) {
                    proto_send_error(seq, cmd, USB_PROTO_ERR_CRC);
                }
            } else {
                proto_dispatch(ver, seq, type, cmd, &s_rx_buf[USB_PROTO_HDR_LEN], payload_len);
            }
        }
        break;

    default:
        s_state = PARSE_WAIT_SOF0;
        break;
    }
}

/* ==========================================================================
 * 对外公共 API
 * ========================================================================== */
void UsbProto_Init(void)
{
    s_state = PARSE_WAIT_SOF0;
    s_rx_pos = 0U;
    s_rx_expected = 0U;
    s_event_mask = 0U;
    s_event_seq = 0U;
    s_initialized = true;
}

void UsbProto_Process(void)
{
    uint8_t chunk[64];
    uint16_t n;
    uint32_t now;

    if (!s_initialized) {
        return;
    }

    now = HAL_GetTick();
    if ((s_state != PARSE_WAIT_SOF0) && ((now - s_last_byte_tick) >= USB_PROTO_FRAME_TIMEOUT_MS)) {
        s_state = PARSE_WAIT_SOF0;
        s_rx_pos = 0U;
    }

    while ((n = UsbCdc_Read(chunk, (uint16_t)sizeof(chunk))) > 0U) {
        now = HAL_GetTick();
        for (uint16_t i = 0U; i < n; ++i) {
            proto_feed_byte(chunk[i], now);
        }
    }
}

void UsbProto_NotifyResChanged(uint8_t source)
{
    if (!s_initialized) {
        return;
    }
    if (((s_event_mask & USB_PROTO_EVENT_MASK_RES) == 0U) || !UsbCdc_IsReady()) {
        return;
    }

    uint8_t payload[10];
    payload[0] = source;
    write_u32_le(&payload[1], PRes_GetOhm());
    write_u16_le(&payload[5], PRes_GetCode());
    write_u16_le(&payload[7], PRes_GetControlWord());
    payload[9] = PRes_GetOnCount();

    ++s_event_seq;
    proto_send_frame(s_event_seq, USB_PROTO_TYPE_EVENT, USB_PROTO_EVT_RES_CHANGED,
                     payload, (uint16_t)sizeof(payload));
}

uint8_t UsbProto_GetEventMask(void)
{
    return s_event_mask;
}
