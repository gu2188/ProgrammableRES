# ProgrammableRES Studio（Rust + Tauri v2 上位机）

面向 **ProgrammableRES 程控电阻板（STM32G474CBT6）** 的现代化工业深色 HMI 上位机控制台，直接通过 USB Full-Speed CDC ACM 虚拟串口（`VID=0xFFFF, PID=0x4741`）运行 V1.0 二进制协议与 CRC-16/MODBUS 硬件校验。

## 目录结构

```text
ProgrammableRES-Host/
├── ui/                  # 工业深色 HMI 前端（零 Node 依赖，Tauri 内嵌打包）
│   ├── index.html
│   ├── styles.css
│   └── app.js
└── src-tauri/           # Rust + Tauri v2 原生后端
    ├── Cargo.toml
    ├── tauri.conf.json
    ├── capabilities/
    ├── icons/
    └── src/
        ├── protocol.rs  # V1.0 二进制帧编解码、CRC-16/MODBUS、1-2-3-3/1-1-2 权码算法及单元测试
        ├── device.rs    # 多线程 USB CDC 串口管理、EVT_RES_CHANGED 异步推送、本地协议仿真器
        ├── lib.rs       # 22 个 Tauri IPC 命令注册
        └── main.rs
```

## 编译与运行

无需安装 Node.js，仅需 Rust 工具链：

```powershell
cd ProgrammableRES-Host/src-tauri

# 运行协议与 CRC16 单元测试
cargo test

# 编译 Release 单文件可执行程序
cargo build --release

# 启动上位机
.\target\release\programmable-res-host.exe
```

## 功能特性

- **自动扫描 COM 发现设备**：启动时自动探测全部 COM 口并发送 V1.0 `CMD_GET_DEV_INFO` + CRC16 握手验证，识别真实 `ProgrammableRES` 设备（显示 UID 与延迟），发现单台设备自动直连；随时可点击顶栏「🔍 扫描」重新探测。
- **运行主控台**：超大阻值数字仪表、动态 15 路继电器串联网络 SVG 拓扑图（点击节点可单路通断）、右侧精密圆形步进调谐盘、4 级十进制分位微调、实时阻值趋势波形与底部 KPI 状态带。
- **15 路继电器 I/O 监控**：绿/灰拟物拨动开关控制 `RLY1..RLY15`、4 级权码阻值贡献条、`0x0000 ~ 0x7FFF` 原始控制字直写。
- **工步编排与方案库**：自由编辑任意数量工步（每步独立设置名称、目标阻值 Ω、保持时间 ms，支持增删改、复制、上/下移及批量等差追加），实时阻值-时间阶梯轮廓图；结束动作支持**保留最后一步状态**或**循环执行（无限/指定轮次）**；支持本地持久化方案库保存、原生 Windows 文件框**导入/导出 JSON 与 CSV**。
- **设备配置与诊断**：参数读写与 Flash 存取、出厂复位，以及主频/继电器/硬件 CRC 自检环形仪表。
- **通信日志与仿真**：全双工 `TX / RX / EVT` 原始 Hex 报文审计表、自定义命令帧测试，并内置完整协议闭环的**本地仿真模式**（无硬件时点「仿真」即可体验全部界面）。
