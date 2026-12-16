//! ProgrammableRES 二进制串口通信协议编解码与 CRC-16/MODBUS 校验模块

use serde::{Deserialize, Serialize};

pub const SOF0: u8 = 0xAA;
pub const SOF1: u8 = 0x55;
pub const PROTO_VER: u8 = 0x01;
pub const MAX_PAYLOAD: usize = 240;

pub const TYPE_REQ: u8 = 0x01;
pub const TYPE_RESP: u8 = 0x02;
pub const TYPE_EVENT: u8 = 0x03;

pub const CMD_PING: u8 = 0x01;
pub const CMD_GET_DEV_INFO: u8 = 0x02;
pub const CMD_GET_SYS_STATUS: u8 = 0x03;

pub const CMD_GET_RES: u8 = 0x10;
pub const CMD_SET_RES: u8 = 0x11;
pub const CMD_STEP_RES: u8 = 0x12;
pub const CMD_SET_CODE: u8 = 0x13;

pub const CMD_GET_RELAYS: u8 = 0x20;
pub const CMD_SET_RELAY_WORD: u8 = 0x21;
pub const CMD_SET_RELAY_ONE: u8 = 0x22;

pub const CMD_GET_CONFIG: u8 = 0x30;
pub const CMD_SET_CONFIG: u8 = 0x31;
pub const CMD_FLASH_SAVE: u8 = 0x32;
pub const CMD_FLASH_LOAD: u8 = 0x33;
pub const CMD_FACTORY_RESET: u8 = 0x34;

pub const CMD_SET_PANEL_LOCK: u8 = 0x40;
pub const CMD_SET_EVENT_MASK: u8 = 0x41;

pub const EVT_RES_CHANGED: u8 = 0x80;

pub const PRES_MIN_OHM: u32 = 100;
pub const PRES_MAX_OHM: u32 = 500_000;
pub const PRES_STEP_OHM: u32 = 100;
pub const PRES_MAX_CODE: u16 = 4999;
pub const PRES_WORD_MASK: u16 = 0x7FFF;

/// 15 路继电器对应电阻权重 (Ω): RLY1..RLY15
pub const RELAY_WEIGHTS: [u32; 15] = [
    100, 200, 300, 300,       // RLY1..4  (×100Ω, 1-2-3-3)
    1_000, 2_000, 3_000, 3_000, // RLY5..8  (×1kΩ, 1-2-3-3)
    10_000, 20_000, 30_000, 30_000, // RLY9..12 (×10kΩ, 1-2-3-3)
    100_000, 100_000, 200_000, // RLY13..15 (×100kΩ, 1-1-2)
];

pub fn cmd_name(cmd: u8) -> &'static str {
    match cmd {
        CMD_PING => "PING",
        CMD_GET_DEV_INFO => "GET_DEV_INFO",
        CMD_GET_SYS_STATUS => "GET_SYS_STATUS",
        CMD_GET_RES => "GET_RES",
        CMD_SET_RES => "SET_RES",
        CMD_STEP_RES => "STEP_RES",
        CMD_SET_CODE => "SET_CODE",
        CMD_GET_RELAYS => "GET_RELAYS",
        CMD_SET_RELAY_WORD => "SET_RELAY_WORD",
        CMD_SET_RELAY_ONE => "SET_RELAY_ONE",
        CMD_GET_CONFIG => "GET_CONFIG",
        CMD_SET_CONFIG => "SET_CONFIG",
        CMD_FLASH_SAVE => "FLASH_SAVE",
        CMD_FLASH_LOAD => "FLASH_LOAD",
        CMD_FACTORY_RESET => "FACTORY_RESET",
        CMD_SET_PANEL_LOCK => "SET_PANEL_LOCK",
        CMD_SET_EVENT_MASK => "SET_EVENT_MASK",
        EVT_RES_CHANGED => "EVT_RES_CHANGED",
        _ => "UNKNOWN",
    }
}

pub fn status_message(status: u8) -> &'static str {
    match status {
        0x00 => "OK",
        0x01 => "CRC 校验失败 (PROTO_ERR_CRC)",
        0x02 => "未知命令字 (PROTO_ERR_UNKNOWN_CMD)",
        0x03 => "载荷长度不符 (PROTO_ERR_BAD_LEN)",
        0x04 => "参数超出范围 (PROTO_ERR_PARAM_RANGE)",
        0x05 => "阻值未按 100Ω 步进对齐 (PROTO_ERR_STEP_ALIGN)",
        0x06 => "Flash 擦写失败 (PROTO_ERR_FLASH_FAIL)",
        0x07 => "协议版本不支持 (PROTO_ERR_UNSUPPORTED_VER)",
        0x08 => "设备忙 (PROTO_ERR_BUSY)",
        _ => "未知错误码",
    }
}

/// 标准 CRC-16/MODBUS（与 STM32G474 硬件 CRC 外设完全一致）
pub fn crc16_modbus(data: &[u8]) -> u16 {
    let mut crc: u16 = 0xFFFF;
    for &b in data {
        crc ^= b as u16;
        for _ in 0..8 {
            if (crc & 0x0001) != 0 {
                crc = (crc >> 1) ^ 0xA001;
            } else {
                crc >>= 1;
            }
        }
    }
    crc
}

pub fn encode_frame(seq: u8, frame_type: u8, cmd: u8, payload: &[u8]) -> Vec<u8> {
    let len = payload.len() as u16;
    let mut frame = Vec::with_capacity(10 + payload.len());
    frame.push(SOF0);
    frame.push(SOF1);
    frame.push(PROTO_VER);
    frame.push(seq);
    frame.push(frame_type);
    frame.push(cmd);
    frame.extend_from_slice(&len.to_le_bytes());
    frame.extend_from_slice(payload);
    let crc = crc16_modbus(&frame[2..]);
    frame.extend_from_slice(&crc.to_le_bytes());
    frame
}

pub fn format_hex(bytes: &[u8]) -> String {
    bytes
        .iter()
        .map(|b| format!("{:02X}", b))
        .collect::<Vec<_>>()
        .join(" ")
}

#[derive(Debug, Clone)]
pub struct ParsedFrame {
    pub ver: u8,
    pub seq: u8,
    pub frame_type: u8,
    pub cmd: u8,
    pub payload: Vec<u8>,
    pub raw: Vec<u8>,
}

#[derive(Debug, Clone, Copy, PartialEq, Eq)]
enum ParseState {
    WaitSof0,
    WaitSof1,
    RecvHdr,
    RecvBody,
}

/// 流式二进制协议拆包状态机
pub struct FrameParser {
    state: ParseState,
    buf: Vec<u8>,
    expected: usize,
}

impl FrameParser {
    pub fn new() -> Self {
        Self {
            state: ParseState::WaitSof0,
            buf: Vec::with_capacity(256),
            expected: 0,
        }
    }

    pub fn reset(&mut self) {
        self.state = ParseState::WaitSof0;
        self.buf.clear();
        self.expected = 0;
    }

    pub fn feed(&mut self, byte: u8) -> Option<ParsedFrame> {
        match self.state {
            ParseState::WaitSof0 => {
                if byte == SOF0 {
                    self.state = ParseState::WaitSof1;
                }
                None
            }
            ParseState::WaitSof1 => {
                if byte == SOF1 {
                    self.buf.clear();
                    self.state = ParseState::RecvHdr;
                } else if byte != SOF0 {
                    self.state = ParseState::WaitSof0;
                }
                None
            }
            ParseState::RecvHdr => {
                self.buf.push(byte);
                if self.buf.len() == 6 {
                    let payload_len = u16::from_le_bytes([self.buf[4], self.buf[5]]) as usize;
                    if payload_len > MAX_PAYLOAD {
                        self.reset();
                    } else {
                        self.expected = 6 + payload_len + 2;
                        self.state = ParseState::RecvBody;
                    }
                }
                None
            }
            ParseState::RecvBody => {
                self.buf.push(byte);
                if self.buf.len() >= self.expected {
                    let payload_len = self.expected - 8;
                    let calc = crc16_modbus(&self.buf[..6 + payload_len]);
                    let rx_crc = u16::from_le_bytes([
                        self.buf[6 + payload_len],
                        self.buf[7 + payload_len],
                    ]);
                    let mut raw = Vec::with_capacity(self.expected + 2);
                    raw.push(SOF0);
                    raw.push(SOF1);
                    raw.extend_from_slice(&self.buf);

                    let frame = if calc == rx_crc {
                        Some(ParsedFrame {
                            ver: self.buf[0],
                            seq: self.buf[1],
                            frame_type: self.buf[2],
                            cmd: self.buf[3],
                            payload: self.buf[6..6 + payload_len].to_vec(),
                            raw,
                        })
                    } else {
                        None
                    };
                    self.reset();
                    return frame;
                }
                None
            }
        }
    }
}

/// 1-2-3-3 / 1-1-2 规范最少串入编码（与 STM32 `prog_res.c` 完全一致）
pub fn calc_control_word(ohm: u32) -> Option<u16> {
    if ohm < PRES_MIN_OHM || ohm > PRES_MAX_OHM || ohm % PRES_STEP_OHM != 0 {
        return None;
    }
    let switched = ohm - 100;
    let d100 = (switched / 100) % 10;
    let d1k = (switched / 1_000) % 10;
    let d10k = (switched / 10_000) % 10;
    let d100k = switched / 100_000;

    // 1-2-3-3 权码：每个数字 0..9 对应哪些电阻串入 (0=串入, 1=旁路)
    // bit0=1, bit1=2, bit2=3, bit3=3 (1 表示串入)
    const DEC_SERIES_MASK: [u16; 10] = [
        0b0000, // 0
        0b0001, // 1
        0b0010, // 2
        0b0100, // 3 (选单个3，误差最小)
        0b0101, // 4 = 1+3
        0b0110, // 5 = 2+3
        0b1100, // 6 = 3+3
        0b1101, // 7 = 1+3+3
        0b1110, // 8 = 2+3+3
        0b1111, // 9 = 1+2+3+3
    ];
    // 1-1-2 权码 (100k, 100k, 200k): 0..4
    const HK_SERIES_MASK: [u16; 5] = [
        0b000, // 0
        0b001, // 100k
        0b100, // 200k (单个200k)
        0b101, // 300k = 100k+200k
        0b111, // 400k = 100k+100k+200k
    ];

    let series_word = DEC_SERIES_MASK[d100 as usize]
        | (DEC_SERIES_MASK[d1k as usize] << 4)
        | (DEC_SERIES_MASK[d10k as usize] << 8)
        | (HK_SERIES_MASK[d100k as usize] << 12);

    // 控制字极性: 1 = 继电器吸合(旁路), 0 = 释放(串入)
    Some((!series_word) & PRES_WORD_MASK)
}

pub fn calc_ohm_from_word(ctrl_word: u16) -> u32 {
    let mut ohm = 100u32;
    for (i, &w) in RELAY_WEIGHTS.iter().enumerate() {
        if (ctrl_word & (1u16 << i)) == 0 {
            ohm += w;
        }
    }
    ohm
}

/* ==========================================================================
 * 协议业务数据结构 (Serialize 给前端)
 * ========================================================================== */
#[derive(Debug, Clone, Serialize, Deserialize)]
pub struct ResState {
    pub actual_ohm: u32,
    pub code: u16,
    pub ctrl_word: u16,
    pub on_count: u8,
}

#[derive(Debug, Clone, Serialize, Deserialize)]
pub struct DevInfo {
    pub proto_major: u8,
    pub proto_minor: u8,
    pub fw_major: u8,
    pub fw_minor: u8,
    pub fw_patch: u8,
    pub uid_hex: String,
    pub min_ohm: u32,
    pub max_ohm: u32,
    pub step_ohm: u32,
    pub relay_count: u8,
    pub model_name: String,
}

#[derive(Debug, Clone, Serialize, Deserialize)]
pub struct SysStatus {
    pub uptime_ms: u32,
    pub sysclk_hz: u32,
    pub flash_dbank: u8,
    pub storage_addr: u32,
    pub crc_selftest: u16,
    pub panel_locked: bool,
    pub event_mask: u8,
    pub usb_rx_bytes: u32,
    pub usb_tx_bytes: u32,
    pub usb_rx_dropped: u32,
    pub usb_tx_dropped: u32,
    pub uart_rx_dropped: u32,
}

#[derive(Debug, Clone, Serialize, Deserialize)]
pub struct DeviceConfig {
    pub step_idx: u8,
    pub boot_mode: u8,
    pub invert_color: u8,
    pub saved_ohm: u32,
    pub flash_valid: bool,
}

#[derive(Debug, Clone, Serialize, Deserialize)]
pub struct ResChangedEvent {
    pub source: u8,
    pub source_name: String,
    pub actual_ohm: u32,
    pub code: u16,
    pub ctrl_word: u16,
    pub on_count: u8,
}

pub fn decode_res_state(data: &[u8]) -> Result<ResState, String> {
    if data.len() != 9 {
        return Err(format!("阻值状态应答长度错误: {}", data.len()));
    }
    Ok(ResState {
        actual_ohm: u32::from_le_bytes([data[0], data[1], data[2], data[3]]),
        code: u16::from_le_bytes([data[4], data[5]]),
        ctrl_word: u16::from_le_bytes([data[6], data[7]]),
        on_count: data[8],
    })
}

pub fn decode_dev_info(data: &[u8]) -> Result<DevInfo, String> {
    if data.len() != 45 {
        return Err(format!("设备信息应答长度错误: {}", data.len()));
    }
    let uid0 = u32::from_le_bytes([data[5], data[6], data[7], data[8]]);
    let uid1 = u32::from_le_bytes([data[9], data[10], data[11], data[12]]);
    let uid2 = u32::from_le_bytes([data[13], data[14], data[15], data[16]]);
    let model_bytes = &data[30..45];
    let end = model_bytes
        .iter()
        .position(|&b| b == 0)
        .unwrap_or(model_bytes.len());
    let model_name = String::from_utf8_lossy(&model_bytes[..end]).to_string();

    Ok(DevInfo {
        proto_major: data[0],
        proto_minor: data[1],
        fw_major: data[2],
        fw_minor: data[3],
        fw_patch: data[4],
        uid_hex: format!("{:08X}{:08X}{:08X}", uid0, uid1, uid2),
        min_ohm: u32::from_le_bytes([data[17], data[18], data[19], data[20]]),
        max_ohm: u32::from_le_bytes([data[21], data[22], data[23], data[24]]),
        step_ohm: u32::from_le_bytes([data[25], data[26], data[27], data[28]]),
        relay_count: data[29],
        model_name,
    })
}

pub fn decode_sys_status(data: &[u8]) -> Result<SysStatus, String> {
    if data.len() != 37 {
        return Err(format!("系统状态应答长度错误: {}", data.len()));
    }
    Ok(SysStatus {
        uptime_ms: u32::from_le_bytes([data[0], data[1], data[2], data[3]]),
        sysclk_hz: u32::from_le_bytes([data[4], data[5], data[6], data[7]]),
        flash_dbank: data[8],
        storage_addr: u32::from_le_bytes([data[9], data[10], data[11], data[12]]),
        crc_selftest: u16::from_le_bytes([data[13], data[14]]),
        panel_locked: data[15] != 0,
        event_mask: data[16],
        usb_rx_bytes: u32::from_le_bytes([data[17], data[18], data[19], data[20]]),
        usb_tx_bytes: u32::from_le_bytes([data[21], data[22], data[23], data[24]]),
        usb_rx_dropped: u32::from_le_bytes([data[25], data[26], data[27], data[28]]),
        usb_tx_dropped: u32::from_le_bytes([data[29], data[30], data[31], data[32]]),
        uart_rx_dropped: u32::from_le_bytes([data[33], data[34], data[35], data[36]]),
    })
}

pub fn decode_config(data: &[u8]) -> Result<DeviceConfig, String> {
    if data.len() != 8 {
        return Err(format!("配置应答长度错误: {}", data.len()));
    }
    Ok(DeviceConfig {
        step_idx: data[0],
        boot_mode: data[1],
        invert_color: data[2],
        saved_ohm: u32::from_le_bytes([data[3], data[4], data[5], data[6]]),
        flash_valid: data[7] != 0,
    })
}

pub fn decode_res_changed_event(data: &[u8]) -> Result<ResChangedEvent, String> {
    if data.len() != 10 {
        return Err(format!("事件载荷长度错误: {}", data.len()));
    }
    let source = data[0];
    let source_name = match source {
        1 => "前面板 EC11".to_string(),
        2 => "USART1 Shell".to_string(),
        _ => format!("未知({})", source),
    };
    Ok(ResChangedEvent {
        source,
        source_name,
        actual_ohm: u32::from_le_bytes([data[1], data[2], data[3], data[4]]),
        code: u16::from_le_bytes([data[5], data[6]]),
        ctrl_word: u16::from_le_bytes([data[7], data[8]]),
        on_count: data[9],
    })
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn verify_doc_crc_and_frames() {
        assert_eq!(crc16_modbus(b"123456789"), 0x4B37);

        // 1. CMD_PING (SEQ=1)
        let ping_req = encode_frame(0x01, TYPE_REQ, CMD_PING, &[]);
        assert_eq!(
            ping_req,
            vec![0xAA, 0x55, 0x01, 0x01, 0x01, 0x01, 0x00, 0x00, 0x6C, 0x36]
        );
        let ping_resp = encode_frame(0x01, TYPE_RESP, CMD_PING, &[0x00]);
        assert_eq!(
            ping_resp,
            vec![0xAA, 0x55, 0x01, 0x01, 0x02, 0x01, 0x01, 0x00, 0x00, 0x23, 0xED]
        );

        // 2. CMD_SET_RES 25500 (SEQ=2)
        let set_req = encode_frame(0x02, TYPE_REQ, CMD_SET_RES, &25500u32.to_le_bytes());
        assert_eq!(
            set_req,
            vec![
                0xAA, 0x55, 0x01, 0x02, 0x01, 0x11, 0x04, 0x00, 0x9C, 0x63, 0x00, 0x00, 0x27, 0xA5
            ]
        );
        let word = calc_control_word(25500).unwrap();
        assert_eq!(word, 0x7D9A);
        assert_eq!(calc_ohm_from_word(word), 25500);
        assert_eq!(word.count_ones(), 10);

        // 3. CMD_GET_RES (SEQ=3)
        let get_req = encode_frame(0x03, TYPE_REQ, CMD_GET_RES, &[]);
        assert_eq!(
            get_req,
            vec![0xAA, 0x55, 0x01, 0x03, 0x01, 0x10, 0x00, 0x00, 0x45, 0xF3]
        );

        // 4. CMD_SET_RELAY_ONE RLY5=1 (SEQ=4)
        let rly_req = encode_frame(0x04, TYPE_REQ, CMD_SET_RELAY_ONE, &[5, 1]);
        assert_eq!(
            rly_req,
            vec![0xAA, 0x55, 0x01, 0x04, 0x01, 0x22, 0x02, 0x00, 0x05, 0x01, 0xFE, 0xF9]
        );

        // 5. CMD_FLASH_SAVE (SEQ=5)
        let save_req = encode_frame(0x05, TYPE_REQ, CMD_FLASH_SAVE, &[]);
        assert_eq!(
            save_req,
            vec![0xAA, 0x55, 0x01, 0x05, 0x01, 0x32, 0x00, 0x00, 0x6D, 0xF9]
        );

        // 6. Error response SEQ=6 CMD=0x11 STATUS=0x04
        let err_resp = encode_frame(0x06, TYPE_RESP, CMD_SET_RES, &[0x04]);
        assert_eq!(
            err_resp,
            vec![0xAA, 0x55, 0x01, 0x06, 0x02, 0x11, 0x01, 0x00, 0x04, 0x27, 0x59]
        );

        // Verify all 5000 codes round-trip cleanly
        for code in 0u16..=PRES_MAX_CODE {
            let ohm = 100 + (code as u32) * 100;
            let w = calc_control_word(ohm).unwrap();
            assert_eq!(calc_ohm_from_word(w), ohm);
        }
    }
}
