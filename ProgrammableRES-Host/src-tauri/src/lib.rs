//! Tauri v2 应用装配与 IPC 命令导出层（设备控制、自动扫描、协议仿真与工步方案管理）

mod device;
mod protocol;
mod recipes;

use device::{ConnectionState, DeviceManager, DiscoveredDevice, PingResult, PortInfo};
use protocol::*;
use recipes::StepRecipe;
use std::sync::Arc;
use std::time::Instant;
use tauri::{AppHandle, State};

#[tauri::command]
fn list_ports() -> Vec<PortInfo> {
    device::enumerate_ports()
}

#[tauri::command]
fn connection_state(mgr: State<'_, Arc<DeviceManager>>) -> ConnectionState {
    mgr.state()
}

#[tauri::command]
async fn scan_devices(
    app: AppHandle,
    mgr: State<'_, Arc<DeviceManager>>,
) -> Result<Vec<DiscoveredDevice>, String> {
    let mgr_clone = Arc::clone(&mgr);
    tauri::async_runtime::spawn_blocking(move || mgr_clone.scan_devices(&app))
        .await
        .map_err(|e| format!("扫描线程异常: {}", e))
}

#[tauri::command]
fn connect_device(
    app: AppHandle,
    mgr: State<'_, Arc<DeviceManager>>,
    port_name: String,
    baudrate: Option<u32>,
    simulated: bool,
) -> Result<ConnectionState, String> {
    mgr.connect(&app, &port_name, baudrate.unwrap_or(115200), simulated)
}

#[tauri::command]
fn disconnect_device(app: AppHandle, mgr: State<'_, Arc<DeviceManager>>) -> ConnectionState {
    mgr.disconnect(&app);
    mgr.state()
}

#[tauri::command]
fn cmd_ping(app: AppHandle, mgr: State<'_, Arc<DeviceManager>>) -> Result<PingResult, String> {
    let t0 = Instant::now();
    mgr.request(&app, CMD_PING, &[], 250)?;
    Ok(PingResult {
        ok: true,
        rtt_ms: (t0.elapsed().as_secs_f64() * 1000.0 * 100.0).round() / 100.0,
    })
}

#[tauri::command]
fn cmd_get_dev_info(app: AppHandle, mgr: State<'_, Arc<DeviceManager>>) -> Result<DevInfo, String> {
    let data = mgr.request(&app, CMD_GET_DEV_INFO, &[], 300)?;
    decode_dev_info(&data)
}

#[tauri::command]
fn cmd_get_sys_status(
    app: AppHandle,
    mgr: State<'_, Arc<DeviceManager>>,
) -> Result<SysStatus, String> {
    let data = mgr.request(&app, CMD_GET_SYS_STATUS, &[], 300)?;
    decode_sys_status(&data)
}

#[tauri::command]
fn cmd_get_res(app: AppHandle, mgr: State<'_, Arc<DeviceManager>>) -> Result<ResState, String> {
    let data = mgr.request(&app, CMD_GET_RES, &[], 250)?;
    decode_res_state(&data)
}

#[tauri::command]
fn cmd_set_res(
    app: AppHandle,
    mgr: State<'_, Arc<DeviceManager>>,
    target_ohm: u32,
) -> Result<ResState, String> {
    let data = mgr.request(&app, CMD_SET_RES, &target_ohm.to_le_bytes(), 250)?;
    decode_res_state(&data)
}

#[tauri::command]
fn cmd_step_res(
    app: AppHandle,
    mgr: State<'_, Arc<DeviceManager>>,
    delta_ohm: i32,
) -> Result<ResState, String> {
    let data = mgr.request(&app, CMD_STEP_RES, &delta_ohm.to_le_bytes(), 250)?;
    decode_res_state(&data)
}

#[tauri::command]
fn cmd_set_code(
    app: AppHandle,
    mgr: State<'_, Arc<DeviceManager>>,
    code: u16,
) -> Result<ResState, String> {
    let data = mgr.request(&app, CMD_SET_CODE, &code.to_le_bytes(), 250)?;
    decode_res_state(&data)
}

#[tauri::command]
fn cmd_get_relays(app: AppHandle, mgr: State<'_, Arc<DeviceManager>>) -> Result<ResState, String> {
    let data = mgr.request(&app, CMD_GET_RELAYS, &[], 250)?;
    decode_res_state(&data)
}

#[tauri::command]
fn cmd_set_relay_word(
    app: AppHandle,
    mgr: State<'_, Arc<DeviceManager>>,
    ctrl_word: u16,
) -> Result<ResState, String> {
    let data = mgr.request(&app, CMD_SET_RELAY_WORD, &ctrl_word.to_le_bytes(), 250)?;
    decode_res_state(&data)
}

#[tauri::command]
fn cmd_set_relay_one(
    app: AppHandle,
    mgr: State<'_, Arc<DeviceManager>>,
    relay_idx: u8,
    state: u8,
) -> Result<ResState, String> {
    let data = mgr.request(&app, CMD_SET_RELAY_ONE, &[relay_idx, state], 250)?;
    decode_res_state(&data)
}

#[tauri::command]
fn cmd_get_config(
    app: AppHandle,
    mgr: State<'_, Arc<DeviceManager>>,
) -> Result<DeviceConfig, String> {
    let data = mgr.request(&app, CMD_GET_CONFIG, &[], 300)?;
    decode_config(&data)
}

#[tauri::command]
fn cmd_set_config(
    app: AppHandle,
    mgr: State<'_, Arc<DeviceManager>>,
    step_idx: u8,
    boot_mode: u8,
    invert_color: u8,
    persist: bool,
) -> Result<DeviceConfig, String> {
    let timeout = if persist { 600 } else { 300 };
    let data = mgr.request(
        &app,
        CMD_SET_CONFIG,
        &[step_idx, boot_mode, invert_color, if persist { 1 } else { 0 }],
        timeout,
    )?;
    decode_config(&data)
}

#[tauri::command]
fn cmd_flash_save(app: AppHandle, mgr: State<'_, Arc<DeviceManager>>) -> Result<u32, String> {
    let data = mgr.request(&app, CMD_FLASH_SAVE, &[], 600)?;
    if data.len() != 4 {
        return Err(format!("FLASH_SAVE 应答长度异常: {}", data.len()));
    }
    Ok(u32::from_le_bytes([data[0], data[1], data[2], data[3]]))
}

#[tauri::command]
fn cmd_flash_load(
    app: AppHandle,
    mgr: State<'_, Arc<DeviceManager>>,
) -> Result<DeviceConfig, String> {
    let data = mgr.request(&app, CMD_FLASH_LOAD, &[], 400)?;
    decode_config(&data)
}

#[tauri::command]
fn cmd_factory_reset(
    app: AppHandle,
    mgr: State<'_, Arc<DeviceManager>>,
) -> Result<DeviceConfig, String> {
    let data = mgr.request(&app, CMD_FACTORY_RESET, &[], 600)?;
    decode_config(&data)
}

#[tauri::command]
fn cmd_set_panel_lock(
    app: AppHandle,
    mgr: State<'_, Arc<DeviceManager>>,
    locked: bool,
) -> Result<bool, String> {
    let data = mgr.request(
        &app,
        CMD_SET_PANEL_LOCK,
        &[if locked { 1 } else { 0 }],
        250,
    )?;
    Ok(data.first().copied().unwrap_or(0) != 0)
}

#[tauri::command]
fn cmd_set_event_mask(
    app: AppHandle,
    mgr: State<'_, Arc<DeviceManager>>,
    mask: u8,
) -> Result<u8, String> {
    let data = mgr.request(&app, CMD_SET_EVENT_MASK, &[mask], 250)?;
    Ok(data.first().copied().unwrap_or(0))
}

#[tauri::command]
fn cmd_raw_hex(
    app: AppHandle,
    mgr: State<'_, Arc<DeviceManager>>,
    cmd: u8,
    payload_hex: String,
) -> Result<String, String> {
    let mut payload = Vec::new();
    let trimmed = payload_hex.trim();
    if !trimmed.is_empty() {
        for tok in trimmed.split_whitespace() {
            let b = u8::from_str_radix(tok.trim_start_matches("0x").trim_start_matches("0X"), 16)
                .map_err(|_| format!("无效十六进制字节: {}", tok))?;
            payload.push(b);
        }
    }
    let resp = mgr.request(&app, cmd, &payload, 500)?;
    Ok(format_hex(&resp))
}

/* ==================== 工步方案持久化与导出/导入 ==================== */
#[tauri::command]
fn list_saved_recipes() -> Result<Vec<StepRecipe>, String> {
    recipes::list_recipes()
}

#[tauri::command]
fn save_recipe(recipe: StepRecipe) -> Result<StepRecipe, String> {
    recipes::save_recipe(recipe)
}

#[tauri::command]
fn delete_recipe(id: String) -> Result<(), String> {
    recipes::delete_recipe(&id)
}

#[tauri::command]
async fn export_recipe_file(recipe: StepRecipe, format: String) -> Result<Option<String>, String> {
    tauri::async_runtime::spawn_blocking(move || recipes::export_recipe_dialog(recipe, &format))
        .await
        .map_err(|e| format!("导出文件异常: {}", e))?
}

#[tauri::command]
async fn import_recipe_file() -> Result<Option<StepRecipe>, String> {
    tauri::async_runtime::spawn_blocking(recipes::import_recipe_dialog)
        .await
        .map_err(|e| format!("导入文件异常: {}", e))?
}

#[tauri::command]
fn open_recipes_folder() -> Result<String, String> {
    recipes::open_recipes_folder()
}

#[cfg_attr(mobile, tauri::mobile_entry_point)]
pub fn run() {
    tauri::Builder::default()
        .manage(Arc::new(DeviceManager::new()))
        .invoke_handler(tauri::generate_handler![
            list_ports,
            scan_devices,
            connection_state,
            connect_device,
            disconnect_device,
            cmd_ping,
            cmd_get_dev_info,
            cmd_get_sys_status,
            cmd_get_res,
            cmd_set_res,
            cmd_step_res,
            cmd_set_code,
            cmd_get_relays,
            cmd_set_relay_word,
            cmd_set_relay_one,
            cmd_get_config,
            cmd_set_config,
            cmd_flash_save,
            cmd_flash_load,
            cmd_factory_reset,
            cmd_set_panel_lock,
            cmd_set_event_mask,
            cmd_raw_hex,
            list_saved_recipes,
            save_recipe,
            delete_recipe,
            export_recipe_file,
            import_recipe_file,
            open_recipes_folder,
        ])
        .run(tauri::generate_context!())
        .expect("error while running ProgrammableRES Studio");
}
