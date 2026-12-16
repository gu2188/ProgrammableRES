//! ProgrammableRES Studio 桌面上位机入口（Windows Release 模式隐藏控制台窗口）

#![cfg_attr(not(debug_assertions), windows_subsystem = "windows")]

fn main() {
    programmable_res_host_lib::run()
}
