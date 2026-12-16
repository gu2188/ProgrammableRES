//! 串口设备连接管理、全 COM 口主动握手发现、本地协议仿真器与事件推送监听

use crate::protocol::*;
use chrono::Local;
use serde::{Deserialize, Serialize};
use serialport::{SerialPort, SerialPortType};
use std::io::{Read, Write};
use std::sync::atomic::{AtomicBool, AtomicU8, Ordering};
use std::sync::mpsc::{self, Receiver, Sender};
use std::sync::{Arc, Mutex};
use std::thread;
use std::time::{Duration, Instant};
use tauri::{AppHandle, Emitter};

#[derive(Debug, Clone, Serialize, Deserialize)]
pub struct PortInfo {
    pub name: String,
    pub label: String,
    pub vid: Option<u16>,
    pub pid: Option<u16>,
    pub product: Option<String>,
    pub serial_number: Option<String>,
    pub is_pres_device: bool,
}

#[derive(Debug, Clone, Serialize, Deserialize)]
pub struct ConnectionState {
    pub connected: bool,
    pub port_name: String,
    pub simulated: bool,
}

#[derive(Debug, Clone, Serialize, Deserialize)]
pub struct CommLogEntry {
    pub timestamp: String,
    pub direction: String, // "TX" | "RX" | "EVT" | "SYS"
    pub cmd_hex: String,
    pub cmd_name: String,
    pub seq: u8,
    pub status: String,
    pub detail: String,
    pub raw_hex: String,
}

#[derive(Debug, Clone, Serialize, Deserialize)]
pub struct PingResult {
    pub ok: bool,
    pub rtt_ms: f64,
}

#[derive(Debug, Clone, Serialize, Deserialize)]
pub struct DiscoveredDevice {
    pub port_name: String,
    pub label: String,
    pub model_name: String,
    pub uid_hex: String,
    pub fw_version: String,
    pub rtt_ms: f64,
    pub vid: Option<u16>,
    pub pid: Option<u16>,
    pub already_connected: bool,
}

/// 主动探测单个未占用的 COM 口是否为 ProgrammableRES 设备（发送 CMD_GET_DEV_INFO + CRC16 验证）
fn probe_single_port(p: &PortInfo) -> Option<DiscoveredDevice> {
    let mut port = serialport::new(&p.name, 115200)
        .timeout(Duration::from_millis(25))
        .open()
        .ok()?;

    let _ = port.write_data_terminal_ready(true);
    let _ = port.write_request_to_send(true);
    let _ = port.clear(serialport::ClearBuffer::All);

    let seq: u8 = 0xA5;
    let req = encode_frame(seq, TYPE_REQ, CMD_GET_DEV_INFO, &[]);
    let t0 = Instant::now();
    port.write_all(&req).ok()?;
    let _ = port.flush();

    let mut parser = FrameParser::new();
    let mut buf = [0u8; 128];
    let deadline = Instant::now() + Duration::from_millis(160);

    while Instant::now() < deadline {
        match port.read(&mut buf) {
            Ok(n) if n > 0 => {
                for &b in &buf[..n] {
                    if let Some(frame) = parser.feed(b) {
                        if frame.ver == PROTO_VER
                            && frame.frame_type == TYPE_RESP
                            && frame.cmd == CMD_GET_DEV_INFO
                            && frame.seq == seq
                            && !frame.payload.is_empty()
                            && frame.payload[0] == 0x00
                        {
                            if let Ok(info) = decode_dev_info(&frame.payload[1..]) {
                                let rtt_ms =
                                    (t0.elapsed().as_secs_f64() * 1000.0 * 100.0).round() / 100.0;
                                return Some(DiscoveredDevice {
                                    port_name: p.name.clone(),
                                    label: format!(
                                        "{} — {} ({})",
                                        p.name,
                                        info.model_name,
                                        &info.uid_hex[info.uid_hex.len().saturating_sub(8)..]
                                    ),
                                    model_name: info.model_name,
                                    uid_hex: info.uid_hex,
                                    fw_version: format!(
                                        "v{}.{}.{}",
                                        info.fw_major, info.fw_minor, info.fw_patch
                                    ),
                                    rtt_ms,
                                    vid: p.vid,
                                    pid: p.pid,
                                    already_connected: false,
                                });
                            }
                        }
                    }
                }
            }
            _ => {}
        }
    }
    None
}

pub fn enumerate_ports() -> Vec<PortInfo> {
    let mut out = Vec::new();
    if let Ok(ports) = serialport::available_ports() {
        for p in ports {
            let mut vid = None;
            let mut pid = None;
            let mut product = None;
            let mut serial_number = None;
            let mut is_pres = false;

            if let SerialPortType::UsbPort(info) = &p.port_type {
                vid = Some(info.vid);
                pid = Some(info.pid);
                product = info.product.clone();
                serial_number = info.serial_number.clone();
                if (info.vid == 0xFFFF && info.pid == 0x4741)
                    || info
                        .product
                        .as_deref()
                        .unwrap_or("")
                        .contains("ProgrammableRES")
                {
                    is_pres = true;
                }
            }

            let label = match &product {
                Some(prod) if !prod.is_empty() => format!("{} — {}", p.port_name, prod),
                _ => match (vid, pid) {
                    (Some(v), Some(d)) => format!("{} (USB {:04X}:{:04X})", p.port_name, v, d),
                    _ => p.port_name.clone(),
                },
            };

            out.push(PortInfo {
                name: p.port_name,
                label,
                vid,
                pid,
                product,
                serial_number,
                is_pres_device: is_pres,
            });
        }
    }
    // 将匹配到的 ProgrammableRES 设备排在最前
    out.sort_by(|a, b| {
        b.is_pres_device
            .cmp(&a.is_pres_device)
            .then_with(|| a.name.cmp(&b.name))
    });
    out
}

/* ==========================================================================
 * 离线仿真下位机（走完整二进制协议编解码与 CRC16 校验，便于无硬件调试 UI）
 * ========================================================================== */
struct SimDevice {
    started_at: Instant,
    ctrl_word: u16,
    step_idx: u8,
    boot_mode: u8,
    invert_color: u8,
    saved_ohm: u32,
    flash_valid: bool,
    panel_locked: bool,
    event_mask: u8,
    usb_rx_bytes: u32,
    usb_tx_bytes: u32,
}

impl SimDevice {
    fn new() -> Self {
        let ctrl_word = calc_control_word(1_000).unwrap_or(0x7FFF);
        Self {
            started_at: Instant::now(),
            ctrl_word,
            step_idx: 1,
            boot_mode: 0,
            invert_color: 0,
            saved_ohm: 1_000,
            flash_valid: true,
            panel_locked: false,
            event_mask: 0,
            usb_rx_bytes: 0,
            usb_tx_bytes: 0,
        }
    }

    fn res_payload(&self) -> Vec<u8> {
        let ohm = calc_ohm_from_word(self.ctrl_word);
        let code = ((ohm.saturating_sub(100)) / 100) as u16;
        let on_count = (self.ctrl_word & PRES_WORD_MASK).count_ones() as u8;
        let mut p = Vec::with_capacity(10);
        p.push(0x00);
        p.extend_from_slice(&ohm.to_le_bytes());
        p.extend_from_slice(&code.to_le_bytes());
        p.extend_from_slice(&self.ctrl_word.to_le_bytes());
        p.push(on_count);
        p
    }

    fn cfg_payload(&self) -> Vec<u8> {
        let mut p = Vec::with_capacity(9);
        p.push(0x00);
        p.push(self.step_idx);
        p.push(self.boot_mode);
        p.push(self.invert_color);
        p.extend_from_slice(&self.saved_ohm.to_le_bytes());
        p.push(if self.flash_valid { 1 } else { 0 });
        p
    }

    fn handle_frame(&mut self, req_bytes: &[u8]) -> Vec<u8> {
        self.usb_rx_bytes = self.usb_rx_bytes.wrapping_add(req_bytes.len() as u32);
        let mut parser = FrameParser::new();
        let mut parsed = None;
        for &b in req_bytes {
            if let Some(f) = parser.feed(b) {
                parsed = Some(f);
            }
        }
        let Some(f) = parsed else {
            return encode_frame(0, TYPE_RESP, 0, &[0x01]);
        };

        let resp_payload: Vec<u8> = match f.cmd {
            CMD_PING => vec![0x00],
            CMD_GET_DEV_INFO => {
                let mut p = vec![0u8; 46];
                p[0] = 0x00;
                p[1] = 1;
                p[2] = 0;
                p[3] = 1;
                p[4] = 0;
                p[5] = 0;
                p[6..10].copy_from_slice(&0x5349_4D30u32.to_le_bytes());
                p[10..14].copy_from_slice(&0x4734_3734u32.to_le_bytes());
                p[14..18].copy_from_slice(&0x0000_0001u32.to_le_bytes());
                p[18..22].copy_from_slice(&PRES_MIN_OHM.to_le_bytes());
                p[22..26].copy_from_slice(&PRES_MAX_OHM.to_le_bytes());
                p[26..30].copy_from_slice(&PRES_STEP_OHM.to_le_bytes());
                p[30] = 15;
                p[31..46].copy_from_slice(b"ProgrammableRES");
                p
            }
            CMD_GET_SYS_STATUS => {
                let mut p = vec![0u8; 38];
                p[0] = 0x00;
                let up = self.started_at.elapsed().as_millis() as u32;
                p[1..5].copy_from_slice(&up.to_le_bytes());
                p[5..9].copy_from_slice(&168_000_000u32.to_le_bytes());
                p[9] = 1;
                p[10..14].copy_from_slice(&0x0801_F800u32.to_le_bytes());
                p[14..16].copy_from_slice(&0x4B37u16.to_le_bytes());
                p[16] = if self.panel_locked { 1 } else { 0 };
                p[17] = self.event_mask;
                p[18..22].copy_from_slice(&self.usb_rx_bytes.to_le_bytes());
                p[22..26].copy_from_slice(&self.usb_tx_bytes.to_le_bytes());
                p
            }
            CMD_GET_RES | CMD_GET_RELAYS => self.res_payload(),
            CMD_SET_RES => {
                if f.payload.len() != 4 {
                    vec![0x03]
                } else {
                    let target = u32::from_le_bytes([
                        f.payload[0],
                        f.payload[1],
                        f.payload[2],
                        f.payload[3],
                    ]);
                    if target < PRES_MIN_OHM || target > PRES_MAX_OHM {
                        vec![0x04]
                    } else if target % PRES_STEP_OHM != 0 {
                        vec![0x05]
                    } else {
                        self.ctrl_word = calc_control_word(target).unwrap();
                        self.res_payload()
                    }
                }
            }
            CMD_STEP_RES => {
                if f.payload.len() != 4 {
                    vec![0x03]
                } else {
                    let delta = i32::from_le_bytes([
                        f.payload[0],
                        f.payload[1],
                        f.payload[2],
                        f.payload[3],
                    ]);
                    let cur = calc_ohm_from_word(self.ctrl_word) as i64;
                    let raw = (cur + delta as i64).clamp(PRES_MIN_OHM as i64, PRES_MAX_OHM as i64);
                    let aligned = (((raw + 50) / 100) * 100) as u32;
                    self.ctrl_word = calc_control_word(aligned.clamp(PRES_MIN_OHM, PRES_MAX_OHM)).unwrap();
                    self.res_payload()
                }
            }
            CMD_SET_CODE => {
                if f.payload.len() != 2 {
                    vec![0x03]
                } else {
                    let code = u16::from_le_bytes([f.payload[0], f.payload[1]]);
                    if code > PRES_MAX_CODE {
                        vec![0x04]
                    } else {
                        let ohm = 100 + (code as u32) * 100;
                        self.ctrl_word = calc_control_word(ohm).unwrap();
                        self.res_payload()
                    }
                }
            }
            CMD_SET_RELAY_WORD => {
                if f.payload.len() != 2 {
                    vec![0x03]
                } else {
                    let word = u16::from_le_bytes([f.payload[0], f.payload[1]]);
                    if word & !PRES_WORD_MASK != 0 {
                        vec![0x04]
                    } else {
                        self.ctrl_word = word;
                        self.res_payload()
                    }
                }
            }
            CMD_SET_RELAY_ONE => {
                if f.payload.len() != 2 {
                    vec![0x03]
                } else {
                    let idx = f.payload[0];
                    let st = f.payload[1];
                    if idx < 1 || idx > 15 || st > 1 {
                        vec![0x04]
                    } else {
                        let bit = 1u16 << (idx - 1);
                        if st != 0 {
                            self.ctrl_word |= bit;
                        } else {
                            self.ctrl_word &= !bit;
                        }
                        self.res_payload()
                    }
                }
            }
            CMD_GET_CONFIG => self.cfg_payload(),
            CMD_SET_CONFIG => {
                if f.payload.len() != 4 {
                    vec![0x03]
                } else {
                    if f.payload[0] != 0xFF {
                        self.step_idx = f.payload[0].min(3);
                    }
                    if f.payload[1] != 0xFF {
                        self.boot_mode = f.payload[1].min(2);
                    }
                    if f.payload[2] != 0xFF {
                        self.invert_color = f.payload[2].min(1);
                    }
                    if f.payload[3] != 0 {
                        self.saved_ohm = calc_ohm_from_word(self.ctrl_word);
                        self.flash_valid = true;
                    }
                    self.cfg_payload()
                }
            }
            CMD_FLASH_SAVE => {
                self.saved_ohm = calc_ohm_from_word(self.ctrl_word);
                self.flash_valid = true;
                let mut p = Vec::with_capacity(5);
                p.push(0x00);
                p.extend_from_slice(&self.saved_ohm.to_le_bytes());
                p
            }
            CMD_FLASH_LOAD => {
                self.ctrl_word = calc_control_word(self.saved_ohm).unwrap_or(0x7FFF);
                self.cfg_payload()
            }
            CMD_FACTORY_RESET => {
                self.step_idx = 1;
                self.boot_mode = 0;
                self.invert_color = 0;
                self.saved_ohm = 1_000;
                self.flash_valid = true;
                self.ctrl_word = calc_control_word(1_000).unwrap();
                self.cfg_payload()
            }
            CMD_SET_PANEL_LOCK => {
                if f.payload.len() != 1 || f.payload[0] > 1 {
                    vec![0x04]
                } else {
                    self.panel_locked = f.payload[0] != 0;
                    vec![0x00, f.payload[0]]
                }
            }
            CMD_SET_EVENT_MASK => {
                if f.payload.len() != 1 {
                    vec![0x03]
                } else {
                    self.event_mask = f.payload[0] & 0x01;
                    vec![0x00, self.event_mask]
                }
            }
            _ => vec![0x02],
        };

        let resp = encode_frame(f.seq, TYPE_RESP, f.cmd, &resp_payload);
        self.usb_tx_bytes = self.usb_tx_bytes.wrapping_add(resp.len() as u32);
        resp
    }
}

/* ==========================================================================
 * 串口连接与线程安全的请求-应答管理器
 * ========================================================================== */
struct SerialTransport {
    port_name: String,
    writer: Box<dyn SerialPort>,
    resp_rx: Receiver<ParsedFrame>,
    stop_flag: Arc<AtomicBool>,
    reader_handle: Option<thread::JoinHandle<()>>,
}

impl Drop for SerialTransport {
    fn drop(&mut self) {
        self.stop_flag.store(true, Ordering::SeqCst);
        if let Some(h) = self.reader_handle.take() {
            let _ = h.join();
        }
    }
}

enum ActiveBackend {
    Disconnected,
    Serial(SerialTransport),
    Simulated(SimDevice),
}

pub struct DeviceManager {
    backend: Mutex<ActiveBackend>,
    seq: AtomicU8,
}

impl DeviceManager {
    pub fn new() -> Self {
        Self {
            backend: Mutex::new(ActiveBackend::Disconnected),
            seq: AtomicU8::new(0),
        }
    }

    fn emit_log(app: &AppHandle, entry: CommLogEntry) {
        let _ = app.emit("comm-log", entry);
    }

    pub fn state(&self) -> ConnectionState {
        let guard = self.backend.lock().unwrap();
        match &*guard {
            ActiveBackend::Disconnected => ConnectionState {
                connected: false,
                port_name: String::new(),
                simulated: false,
            },
            ActiveBackend::Serial(s) => ConnectionState {
                connected: true,
                port_name: s.port_name.clone(),
                simulated: false,
            },
            ActiveBackend::Simulated(_) => ConnectionState {
                connected: true,
                port_name: "VIRTUAL-SIM".to_string(),
                simulated: true,
            },
        }
    }

    pub fn connect(
        &self,
        app: &AppHandle,
        port_name: &str,
        baudrate: u32,
        simulated: bool,
    ) -> Result<ConnectionState, String> {
        self.disconnect(app);

        if simulated {
            {
                let mut guard = self.backend.lock().unwrap();
                *guard = ActiveBackend::Simulated(SimDevice::new());
            }
            Self::emit_log(
                app,
                CommLogEntry {
                    timestamp: Local::now().format("%H:%M:%S%.3f").to_string(),
                    direction: "SYS".into(),
                    cmd_hex: "--".into(),
                    cmd_name: "SIM_CONNECT".into(),
                    seq: 0,
                    status: "OK".into(),
                    detail: "已连接本地仿真程控电阻板（完整 V1.0 协议与 CRC-16/MODBUS 环回）".into(),
                    raw_hex: String::new(),
                },
            );
            return Ok(self.state());
        }

        let mut port = serialport::new(port_name, baudrate)
            .timeout(Duration::from_millis(25))
            .open()
            .map_err(|e| format!("打开串口 {} 失败: {}", port_name, e))?;

        // 必须拉高 DTR，符合 ProgrammableRES USB CDC 协议规范
        let _ = port.write_data_terminal_ready(true);
        let _ = port.write_request_to_send(true);
        let _ = port.clear(serialport::ClearBuffer::All);

        let mut reader = port
            .try_clone()
            .map_err(|e| format!("克隆串口读句柄失败: {}", e))?;

        let (resp_tx, resp_rx): (Sender<ParsedFrame>, Receiver<ParsedFrame>) = mpsc::channel();
        let stop_flag = Arc::new(AtomicBool::new(false));
        let stop_clone = Arc::clone(&stop_flag);
        let app_clone = app.clone();

        let reader_handle = thread::spawn(move || {
            let mut parser = FrameParser::new();
            let mut buf = [0u8; 256];
            let mut last_rx = Instant::now();

            while !stop_clone.load(Ordering::SeqCst) {
                match reader.read(&mut buf) {
                    Ok(n) if n > 0 => {
                        if last_rx.elapsed() > Duration::from_millis(120) {
                            parser.reset();
                        }
                        last_rx = Instant::now();
                        for &b in &buf[..n] {
                            if let Some(frame) = parser.feed(b) {
                                if frame.frame_type == TYPE_EVENT
                                    && frame.cmd == EVT_RES_CHANGED
                                {
                                    if let Ok(evt) = decode_res_changed_event(&frame.payload) {
                                        let _ = app_clone.emit("device-res-changed", &evt);
                                        Self::emit_log(
                                            &app_clone,
                                            CommLogEntry {
                                                timestamp: Local::now()
                                                    .format("%H:%M:%S%.3f")
                                                    .to_string(),
                                                direction: "EVT".into(),
                                                cmd_hex: format!("0x{:02X}", frame.cmd),
                                                cmd_name: cmd_name(frame.cmd).into(),
                                                seq: frame.seq,
                                                status: "EVENT".into(),
                                                detail: format!(
                                                    "[{}] 阻值变更 -> {} Ω (字 0x{:04X})",
                                                    evt.source_name, evt.actual_ohm, evt.ctrl_word
                                                ),
                                                raw_hex: format_hex(&frame.raw),
                                            },
                                        );
                                    }
                                } else {
                                    let _ = resp_tx.send(frame);
                                }
                            }
                        }
                    }
                    Ok(_) => {}
                    Err(ref e) if e.kind() == std::io::ErrorKind::TimedOut => {}
                    Err(e) => {
                        let _ = app_clone.emit(
                            "device-disconnected",
                            format!("串口读取中断: {}", e),
                        );
                        break;
                    }
                }
            }
        });

        {
            let mut guard = self.backend.lock().unwrap();
            *guard = ActiveBackend::Serial(SerialTransport {
                port_name: port_name.to_string(),
                writer: port,
                resp_rx,
                stop_flag,
                reader_handle: Some(reader_handle),
            });
        }

        Self::emit_log(
            app,
            CommLogEntry {
                timestamp: Local::now().format("%H:%M:%S%.3f").to_string(),
                direction: "SYS".into(),
                cmd_hex: "--".into(),
                cmd_name: "CONNECT".into(),
                seq: 0,
                status: "OK".into(),
                detail: format!("已打开 USB CDC 端口 {} ({} bps, DTR=1)", port_name, baudrate),
                raw_hex: String::new(),
            },
        );

        Ok(self.state())
    }

    /// 扫描所有 COM 口并通过协议握手自动识别 ProgrammableRES 设备
    pub fn scan_devices(&self, app: &AppHandle) -> Vec<DiscoveredDevice> {
        let ports = enumerate_ports();
        let active_state = self.state();
        let mut found = Vec::new();

        // 若当前已连接真实串口，直接通过现有链路验证，不中断连接
        if active_state.connected && !active_state.simulated {
            let t0 = Instant::now();
            if let Ok(data) = self.request(app, CMD_GET_DEV_INFO, &[], 200) {
                if let Ok(info) = decode_dev_info(&data) {
                    let rtt_ms = (t0.elapsed().as_secs_f64() * 1000.0 * 100.0).round() / 100.0;
                    let matched = ports.iter().find(|p| p.name == active_state.port_name);
                    found.push(DiscoveredDevice {
                        port_name: active_state.port_name.clone(),
                        label: format!(
                            "{} — {} ({})",
                            active_state.port_name,
                            info.model_name,
                            &info.uid_hex[info.uid_hex.len().saturating_sub(8)..]
                        ),
                        model_name: info.model_name,
                        uid_hex: info.uid_hex,
                        fw_version: format!(
                            "v{}.{}.{}",
                            info.fw_major, info.fw_minor, info.fw_patch
                        ),
                        rtt_ms,
                        vid: matched.and_then(|m| m.vid),
                        pid: matched.and_then(|m| m.pid),
                        already_connected: true,
                    });
                }
            }
        }

        // 依次探测其他未被当前会话占用的 COM 口
        let mut probed_count = 0usize;
        for p in &ports {
            if active_state.connected && !active_state.simulated && p.name == active_state.port_name
            {
                continue;
            }
            probed_count += 1;
            if let Some(dev) = probe_single_port(p) {
                found.push(dev);
            }
        }

        Self::emit_log(
            app,
            CommLogEntry {
                timestamp: Local::now().format("%H:%M:%S%.3f").to_string(),
                direction: "SYS".into(),
                cmd_hex: "0x02".into(),
                cmd_name: "AUTO_SCAN".into(),
                seq: 0,
                status: if found.is_empty() { "NONE" } else { "FOUND" }.into(),
                detail: format!(
                    "已探测 {} 个串口，发现 {} 台 ProgrammableRES 设备",
                    probed_count + if active_state.connected && !active_state.simulated { 1 } else { 0 },
                    found.len()
                ),
                raw_hex: found
                    .iter()
                    .map(|d| format!("{}({})", d.port_name, d.fw_version))
                    .collect::<Vec<_>>()
                    .join(", "),
            },
        );

        found
    }

    pub fn disconnect(&self, app: &AppHandle) {
        let was_connected = {
            let mut guard = self.backend.lock().unwrap();
            let prev = !matches!(*guard, ActiveBackend::Disconnected);
            *guard = ActiveBackend::Disconnected;
            prev
        };

        if was_connected {
            Self::emit_log(
                app,
                CommLogEntry {
                    timestamp: Local::now().format("%H:%M:%S%.3f").to_string(),
                    direction: "SYS".into(),
                    cmd_hex: "--".into(),
                    cmd_name: "DISCONNECT".into(),
                    seq: 0,
                    status: "OK".into(),
                    detail: "设备连接已断开".into(),
                    raw_hex: String::new(),
                },
            );
        }
    }

    /// 执行一次同步请求-应答事务，返回去掉首字节 status 后的业务载荷
    pub fn request(
        &self,
        app: &AppHandle,
        cmd: u8,
        payload: &[u8],
        timeout_ms: u64,
    ) -> Result<Vec<u8>, String> {
        let mut guard = self.backend.lock().unwrap();

        let seq = self.seq.fetch_add(1, Ordering::Relaxed).wrapping_add(1);
        let req_frame = encode_frame(seq, TYPE_REQ, cmd, payload);

        Self::emit_log(
            app,
            CommLogEntry {
                timestamp: Local::now().format("%H:%M:%S%.3f").to_string(),
                direction: "TX".into(),
                cmd_hex: format!("0x{:02X}", cmd),
                cmd_name: cmd_name(cmd).into(),
                seq,
                status: "SENT".into(),
                detail: format!("载荷 {} B", payload.len()),
                raw_hex: format_hex(&req_frame),
            },
        );

        let resp_frame = match &mut *guard {
            ActiveBackend::Disconnected => {
                return Err("设备未连接，请先选择 USB 串口或启用仿真模式".into());
            }
            ActiveBackend::Simulated(sim) => {
                let resp_bytes = sim.handle_frame(&req_frame);
                let mut parser = FrameParser::new();
                let mut out = None;
                for &b in &resp_bytes {
                    if let Some(f) = parser.feed(b) {
                        out = Some(f);
                    }
                }
                out.ok_or_else(|| "仿真应答帧解析失败".to_string())?
            }
            ActiveBackend::Serial(serial) => {
                // 清空可能滞留的旧应答
                while serial.resp_rx.try_recv().is_ok() {}

                serial
                    .writer
                    .write_all(&req_frame)
                    .and_then(|_| serial.writer.flush())
                    .map_err(|e| format!("串口发送失败: {}", e))?;

                let deadline = Instant::now() + Duration::from_millis(timeout_ms);
                loop {
                    let remain = deadline.saturating_duration_since(Instant::now());
                    if remain.is_zero() {
                        Self::emit_log(
                            app,
                            CommLogEntry {
                                timestamp: Local::now().format("%H:%M:%S%.3f").to_string(),
                                direction: "RX".into(),
                                cmd_hex: format!("0x{:02X}", cmd),
                                cmd_name: cmd_name(cmd).into(),
                                seq,
                                status: "TIMEOUT".into(),
                                detail: format!("等待应答超时 ({} ms)", timeout_ms),
                                raw_hex: String::new(),
                            },
                        );
                        return Err(format!("命令 {} 应答超时 ({} ms)", cmd_name(cmd), timeout_ms));
                    }
                    match serial.resp_rx.recv_timeout(remain) {
                        Ok(frame) => {
                            if frame.ver == PROTO_VER
                                && frame.frame_type == TYPE_RESP
                                && frame.seq == seq
                                && frame.cmd == cmd
                            {
                                break frame;
                            }
                        }
                        Err(_) => {
                            Self::emit_log(
                                app,
                                CommLogEntry {
                                    timestamp: Local::now().format("%H:%M:%S%.3f").to_string(),
                                    direction: "RX".into(),
                                    cmd_hex: format!("0x{:02X}", cmd),
                                    cmd_name: cmd_name(cmd).into(),
                                    seq,
                                    status: "TIMEOUT".into(),
                                    detail: format!("等待应答超时 ({} ms)", timeout_ms),
                                    raw_hex: String::new(),
                                },
                            );
                            return Err(format!(
                                "命令 {} 应答超时 ({} ms)",
                                cmd_name(cmd),
                                timeout_ms
                            ));
                        }
                    }
                }
            }
        };

        if resp_frame.payload.is_empty() {
            return Err("设备应答载荷为空".into());
        }

        let status = resp_frame.payload[0];
        let status_txt = if status == 0x00 {
            "OK".to_string()
        } else {
            format!("ERR 0x{:02X}", status)
        };

        Self::emit_log(
            app,
            CommLogEntry {
                timestamp: Local::now().format("%H:%M:%S%.3f").to_string(),
                direction: "RX".into(),
                cmd_hex: format!("0x{:02X}", resp_frame.cmd),
                cmd_name: cmd_name(resp_frame.cmd).into(),
                seq: resp_frame.seq,
                status: status_txt,
                detail: status_message(status).into(),
                raw_hex: format_hex(&resp_frame.raw),
            },
        );

        if status != 0x00 {
            return Err(format!(
                "设备返回错误 [0x{:02X}]: {}",
                status,
                status_message(status)
            ));
        }

        Ok(resp_frame.payload[1..].to_vec())
    }
}
