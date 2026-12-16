// ProgrammableRES Studio — Rust + Tauri v2 工业 HMI 前端控制器
(() => {
  const tauri = window.__TAURI__;
  const invoke = tauri?.core?.invoke;
  const listen = tauri?.event?.listen;

  const STEP_VALUES = [100, 1000, 10000, 100000];
  const STEP_LABELS = ["100 Ω", "1 kΩ", "10 kΩ", "100 kΩ"];
  const RELAY_WEIGHTS = [
    { idx: 1,  ohm: 100,    label: "100 Ω",  group: "×100Ω" },
    { idx: 2,  ohm: 200,    label: "200 Ω",  group: "×100Ω" },
    { idx: 3,  ohm: 300,    label: "300 Ω",  group: "×100Ω" },
    { idx: 4,  ohm: 300,    label: "300 Ω",  group: "×100Ω" },
    { idx: 5,  ohm: 1000,   label: "1 kΩ",   group: "×1kΩ"  },
    { idx: 6,  ohm: 2000,   label: "2 kΩ",   group: "×1kΩ"  },
    { idx: 7,  ohm: 3000,   label: "3 kΩ",   group: "×1kΩ"  },
    { idx: 8,  ohm: 3000,   label: "3 kΩ",   group: "×1kΩ"  },
    { idx: 9,  ohm: 10000,  label: "10 kΩ",  group: "×10kΩ" },
    { idx: 10, ohm: 20000,  label: "20 kΩ",  group: "×10kΩ" },
    { idx: 11, ohm: 30000,  label: "30 kΩ",  group: "×10kΩ" },
    { idx: 12, ohm: 30000,  label: "30 kΩ",  group: "×10kΩ" },
    { idx: 13, ohm: 100000, label: "100 kΩ", group: "×100kΩ" },
    { idx: 14, ohm: 100000, label: "100 kΩ", group: "×100kΩ" },
    { idx: 15, ohm: 200000, label: "200 kΩ", group: "×100kΩ" },
  ];

  const state = {
    connected: false,
    simulated: false,
    portName: "",
    ohm: 1000,
    code: 9,
    ctrlWord: 0x7fdf,
    onCount: 14,
    stepIdx: 1,
    panelLocked: false,
    eventMask: 1,
    trend: [1000],
    logs: [],
    discoveredPorts: {},
    scanning: false,
    savedRecipes: [],
    activeRecipeId: "",
    endAction: "keep_last", // "keep_last" | "loop"
    loopCount: 0,
    sweepPoints: [],
    sweepIndex: -1,
    sweepRound: 0,
    sweepStepDeadline: 0,
    sweepTimer: null,
    sweepCountdownTimer: null,
    sweepRunning: false,
    statusTimer: null,
    topologyMode: "3d",
    activeView: "control",
    knobAngle: 0,
    theme:
      new URLSearchParams(window.location.search).get("theme") ||
      (localStorage.getItem("pr_theme") === "light" ? "light" : "dark"),
  };

  let topology3d = null;
  let wheelPendingOhm = null;
  let wheelSendTimer = null;
  let lastOfflineToastAt = 0;

  const $ = (id) => document.getElementById(id);

  /* ================= 工具函数 ================= */
  let toastTimer = null;
  function showToast(msg, isError = false) {
    const el = $("toast");
    el.textContent = msg;
    el.className = "toast show" + (isError ? " error" : "");
    clearTimeout(toastTimer);
    toastTimer = setTimeout(() => el.classList.remove("show"), 2600);
  }

  function formatOhmShort(ohm) {
    if (ohm >= 1000) {
      const k = ohm / 1000;
      return `${Number.isInteger(k) ? k.toFixed(1) : k.toFixed(1)} kΩ`;
    }
    return `${ohm} Ω`;
  }

  function formatUptime(ms) {
    const totalSec = Math.floor(ms / 1000);
    const h = String(Math.floor(totalSec / 3600)).padStart(2, "0");
    const m = String(Math.floor((totalSec % 3600) / 60)).padStart(2, "0");
    const s = String(totalSec % 60).padStart(2, "0");
    return `${h}:${m}:${s}`;
  }

  function parseOhmInput(text) {
    const s = text.trim().toLowerCase().replace(/ω|ohm|,/g, "");
    if (!s) return null;
    const isK = s.endsWith("k");
    const num = Number(isK ? s.slice(0, -1) : s);
    if (!Number.isFinite(num)) return null;
    const raw = Math.round(isK ? num * 1000 : num);
    const aligned = Math.round(raw / 100) * 100;
    return Math.min(500000, Math.max(100, aligned));
  }

  /* ================= 界面渲染 ================= */
  function updateConnectionUI() {
    const ind = $("connIndicator");
    const text = $("connText");
    const btn = $("btnConnect");
    const hudState = $("hudState");

    if (state.connected) {
      ind.className = "conn-indicator " + (state.simulated ? "sim" : "online");
      text.textContent = state.simulated ? "仿真在线" : state.portName;
      btn.textContent = "断开";
      btn.classList.add("disconnect");
      if (hudState) {
        hudState.textContent = state.panelLocked ? "● 面板锁定" : "● 正常在线";
        hudState.className = "text-emerald";
      }
    } else {
      ind.className = "conn-indicator";
      text.textContent = "未连接";
      btn.textContent = "连接";
      btn.classList.remove("disconnect");
      if (hudState) {
        hudState.textContent = "● 离线";
        hudState.className = "text-muted";
      }
    }
    if (topology3d) {
      topology3d.setState({ connected: state.connected });
    }
  }

  function updatePanelLockUI() {
    const btn = $("btnPanelLock");
    if ($("panelLockLabel")) {
      $("panelLockLabel").textContent = state.panelLocked ? "已锁定" : "面板锁";
    }
    btn.classList.toggle("locked", state.panelLocked);
    updateConnectionUI();
  }

  function applyTheme(theme) {
    state.theme = theme === "light" ? "light" : "dark";
    document.documentElement.dataset.theme = state.theme;
    localStorage.setItem("pr_theme", state.theme);
    if ($("themeLabel")) {
      $("themeLabel").textContent = state.theme === "light" ? "深色" : "明亮";
    }
    if (topology3d && typeof topology3d.setTheme === "function") {
      topology3d.setTheme(state.theme);
    }
  }

  function updateStepUI() {
    if ($("ringStepLabel")) {
      $("ringStepLabel").textContent = STEP_LABELS[state.stepIdx];
    }
    document.querySelectorAll(".digit-cell").forEach((el) => {
      el.classList.toggle("active-step", Number(el.dataset.step) === state.stepIdx);
    });
    document.querySelectorAll(".step-pill").forEach((btn) => {
      btn.classList.toggle("active", Number(btn.dataset.stepIdx) === state.stepIdx);
    });
  }

  function updateKnobVisual(ohm, angleDeltaDeg = 0) {
    if (angleDeltaDeg !== 0) {
      state.knobAngle += angleDeltaDeg;
    }
    const rotor = $("knobRotor");
    if (rotor) {
      rotor.style.transform = `rotate(${state.knobAngle}deg)`;
    }
    const arc = $("knobArc");
    if (arc) {
      // 对数映射 100Ω ~ 500kΩ 到 270° 发光弧线 (总弧长 292.17)
      const clamped = Math.min(500000, Math.max(100, ohm));
      const norm = (Math.log10(clamped) - 2) / (Math.log10(500000) - 2);
      const arcLen = 292.17;
      arc.setAttribute("stroke-dashoffset", String((arcLen * (1 - norm)).toFixed(2)));
    }
  }

  function nudgeByKnob(dir) {
    const step = STEP_VALUES[state.stepIdx];
    updateKnobVisual(state.ohm, dir * 18);

    if (!state.connected) {
      const now = Date.now();
      if (now - lastOfflineToastAt > 1800) {
        lastOfflineToastAt = now;
        showToast("请先连接设备或点击「仿真」", true);
      }
      return;
    }

    const base = wheelPendingOhm !== null ? wheelPendingOhm : state.ohm;
    const next = Math.min(500000, Math.max(100, Math.round((base + dir * step) / 100) * 100));
    if (next === base) return;

    wheelPendingOhm = next;
    // 先即时更新旋钮弧线和读数输入，避免高速滚轮卡顿
    updateKnobVisual(next, 0);
    if ($("inputTargetOhm")) $("inputTargetOhm").value = String(next);
    if ($("heroExactOhm")) $("heroExactOhm").textContent = `${next.toLocaleString("en-US")} Ω`;

    clearTimeout(wheelSendTimer);
    wheelSendTimer = setTimeout(async () => {
      const target = wheelPendingOhm;
      wheelPendingOhm = null;
      if (target !== null && state.connected) {
        try {
          const res = await callCmd("cmd_set_res", { targetOhm: target });
          applyResState(res, true);
        } catch (_) {}
      }
    }, 45);
  }

  function applyResState(res, recordTrend = true) {
    state.ohm = res.actual_ohm;
    state.code = res.code;
    state.ctrlWord = res.ctrl_word;
    state.onCount = res.on_count;

    if (recordTrend) {
      state.trend.push(state.ohm);
      if (state.trend.length > 48) state.trend.shift();
    }

    // 1. 顶部滑条
    $("topOhmSlider").value = String(state.ohm);
    const pct = (((state.ohm - 100) / 499900) * 100).toFixed(1);
    $("topPctText").textContent = `${pct}%`;

    // 2. 超大数字位
    const d100k = Math.floor(state.ohm / 100000) % 10;
    const d10k = Math.floor(state.ohm / 10000) % 10;
    const d1k = Math.floor(state.ohm / 1000) % 10;
    const d100 = Math.floor(state.ohm / 100) % 10;
    const digits = [d100k, d10k, d1k, d100];
    const cells = document.querySelectorAll(".digit-cell");
    cells[0].textContent = String(d100k);
    cells[0].classList.toggle("dim", state.ohm < 100000 && state.stepIdx !== 3);
    cells[1].textContent = String(d10k);
    cells[1].classList.toggle("dim", state.ohm < 10000 && state.stepIdx !== 2);
    cells[2].textContent = String(d1k);
    cells[2].classList.remove("dim");
    cells[3].textContent = String(d100);
    cells[3].classList.remove("dim");

    $("heroExactOhm").textContent = `${state.ohm.toLocaleString("en-US")} Ω`;
    $("inputTargetOhm").value = String(state.ohm);
    if ($("inputTargetCode")) $("inputTargetCode").value = String(state.code);

    const hexStr = `0x${state.ctrlWord.toString(16).toUpperCase().padStart(4, "0")}`;
    if ($("cleanCtrlHex")) $("cleanCtrlHex").textContent = hexStr;
    if ($("cleanRelayPill")) {
      $("cleanRelayPill").textContent = `${String(state.onCount).padStart(2, "0")} / 15 吸合`;
    }

    // 更新旋钮弧线与经典阻值高亮
    updateKnobVisual(state.ohm, 0);
    document.querySelectorAll(".classic-preset-btn").forEach((btn) => {
      btn.classList.toggle("active", Number(btn.dataset.preset) === state.ohm);
    });

    // 诊断环形仪表 (配置页)
    if ($("diagRelays")) $("diagRelays").textContent = String(state.onCount);
    const circ = 276.46;
    if ($("gaugeArcRelays")) {
      $("gaugeArcRelays").setAttribute("stroke-dashoffset", String(circ * (1 - state.onCount / 15)));
    }

    // 控制字输入框 & 15路继电器开关 + 3D 真实 PCB 模型联动
    if ($("inputRelayWord")) $("inputRelayWord").value = hexStr;
    renderRelayMatrix();
    if (topology3d) {
      topology3d.setState({
        ctrlWord: state.ctrlWord,
        ohm: state.ohm,
        connected: state.connected,
      });
    }
  }

  /* ================= SVG 15 路继电器串联网络动态拓扑图 ================= */
  function renderTopologySvg() {
    const svg = $("topologySvg");
    const groups = [
      { title: "×100Ω", items: [0, 1, 2, 3], x: 102 },
      { title: "×1kΩ",  items: [4, 5, 6, 7], x: 266 },
      { title: "×10kΩ", items: [8, 9, 10, 11], x: 430 },
      { title: "×100kΩ",items: [12, 13, 14], x: 594 },
    ];

    let html = `
      <defs>
        <filter id="glowG"><feGaussianBlur stdDeviation="2.2" result="b"/><feMerge><feMergeNode in="b"/><feMergeNode in="SourceGraphic"/></feMerge></filter>
      </defs>
      <!-- 主干线与端口 -->
      <line x1="18" y1="86" x2="742" y2="86" stroke="#2d3640" stroke-width="2" />
      <circle cx="18" cy="86" r="5" fill="#38bdf8" />
      <text x="18" y="108" fill="#9aa5b1" font-size="10" text-anchor="middle" font-family="Consolas">IN</text>
      <circle cx="742" cy="86" r="5" fill="#3ee29b" />
      <text x="742" y="108" fill="#9aa5b1" font-size="10" text-anchor="middle" font-family="Consolas">OUT</text>
      <!-- 固定电阻 R1=100Ω -->
      <rect x="38" y="74" width="48" height="24" rx="4" fill="#2c2418" stroke="#f59e0b" stroke-width="1.5" />
      <text x="62" y="89" fill="#fcd34d" font-size="10" text-anchor="middle" font-family="Consolas">R1 100Ω</text>
      <text x="62" y="65" fill="#7c8794" font-size="9" text-anchor="middle">固定串入</text>
    `;

    for (const g of groups) {
      const w = g.items.length * 36 + 10;
      html += `
        <rect x="${g.x}" y="18" width="${w}" height="122" rx="7" fill="rgba(255,255,255,0.02)" stroke="#2c343d" />
        <text x="${g.x + w / 2}" y="33" fill="#8f9aa6" font-size="10" text-anchor="middle" font-family="Consolas">${g.title}</text>
      `;

      g.items.forEach((bitIdx, k) => {
        const cx = g.x + 23 + k * 36;
        const isBypass = ((state.ctrlWord >> bitIdx) & 1) === 1;
        const rInfo = RELAY_WEIGHTS[bitIdx];

        // 上路：继电器旁路支路 (吸合时翡翠绿发光)
        const bypassColor = isBypass ? "#3ee29b" : "#3a444f";
        // 下路：精密电阻串入支路 (释放时琥珀亮起)
        const resStroke = isBypass ? "#353e47" : "#f59e0b";
        const resFill = isBypass ? "#1b2025" : "#312617";
        const resText = isBypass ? "#5d6875" : "#fde68a";

        html += `
          <g class="topo-node" data-rly="${rInfo.idx}" style="cursor:pointer">
            <line x1="${cx - 12}" y1="86" x2="${cx - 12}" y2="54" stroke="${bypassColor}" stroke-width="${isBypass ? 2 : 1.2}" />
            <line x1="${cx + 12}" y1="86" x2="${cx + 12}" y2="54" stroke="${bypassColor}" stroke-width="${isBypass ? 2 : 1.2}" />
            <line x1="${cx - 12}" y1="54" x2="${cx + 12}" y2="${isBypass ? 54 : 44}" stroke="${bypassColor}" stroke-width="${isBypass ? 2.4 : 1.6}" ${isBypass ? 'filter="url(#glowG)"' : ''} />
            <circle cx="${cx - 12}" cy="54" r="2.2" fill="${bypassColor}" />
            <circle cx="${cx + 12}" cy="54" r="2.2" fill="${bypassColor}" />
            <rect x="${cx - 14}" y="76" width="28" height="20" rx="3" fill="${resFill}" stroke="${resStroke}" stroke-width="1.3" />
            <text x="${cx}" y="89" fill="${resText}" font-size="8.5" text-anchor="middle" font-family="Consolas">${rInfo.label.replace(" ", "")}</text>
            <text x="${cx}" y="114" fill="${isBypass ? "#3ee29b" : "#9aa5b1"}" font-size="9" text-anchor="middle" font-family="Consolas">K${rInfo.idx}</text>
            <circle cx="${cx}" cy="127" r="4" fill="${isBypass ? "#2dc482" : "#444e59"}" />
          </g>
        `;
      });
    }

    svg.innerHTML = html;
    svg.querySelectorAll(".topo-node").forEach((node) => {
      node.addEventListener("click", () => {
        const idx = Number(node.dataset.rly);
        const curOn = ((state.ctrlWord >> (idx - 1)) & 1) === 1;
        setRelayOne(idx, curOn ? 0 : 1);
      });
    });
  }

  /* ================= 底部阻值趋势面积折线图 ================= */
  function renderTrendChart() {
    const svg = $("trendChart");
    const pts = state.trend.length > 1 ? state.trend : [state.ohm, state.ohm];
    const min = Math.min(...pts);
    const max = Math.max(...pts);
    const span = Math.max(1000, max - min);
    const lo = Math.max(0, min - span * 0.15);
    const hi = max + span * 0.15;

    const w = 320;
    const h = 92;
    const padY = 8;
    const coords = pts.map((v, i) => {
      const x = (i / Math.max(1, pts.length - 1)) * w;
      const y = h - padY - ((v - lo) / Math.max(1, hi - lo)) * (h - padY * 2);
      return [x.toFixed(1), y.toFixed(1)];
    });

    const linePath = coords.map((c, i) => `${i === 0 ? "M" : "L"}${c[0]},${c[1]}`).join(" ");
    const areaPath = `${linePath} L${w},${h} L0,${h} Z`;
    $("trendRange").textContent = `${formatOhmShort(min)} – ${formatOhmShort(max)}`;

    svg.innerHTML = `
      <defs>
        <linearGradient id="trendGrad" x1="0" y1="0" x2="0" y2="1">
          <stop offset="0%" stop-color="#2563eb" stop-opacity="0.72" />
          <stop offset="100%" stop-color="#1e3a8a" stop-opacity="0.06" />
        </linearGradient>
      </defs>
      <path d="${areaPath}" fill="url(#trendGrad)" />
      <path d="${linePath}" fill="none" stroke="#38bdf8" stroke-width="2" />
    `;
  }

  /* ================= 视图2: 15 路继电器 IO 矩阵 ================= */
  function buildRelayGridOnce() {
    const low = $("relayGridLow");
    const high = $("relayGridHigh");
    low.innerHTML = "";
    high.innerHTML = "";

    RELAY_WEIGHTS.forEach((r) => {
      const tile = document.createElement("div");
      tile.className = "relay-tile";
      tile.id = `relayTile-${r.idx}`;
      tile.innerHTML = `
        <div class="relay-meta">
          <strong>RLY${String(r.idx).padStart(2, "0")}</strong>
          <small>${r.label} · <span class="r-state">串入</span></small>
        </div>
        <div class="io-knob" title="点击切换继电器通断"></div>
      `;
      tile.addEventListener("click", () => {
        const curOn = ((state.ctrlWord >> (r.idx - 1)) & 1) === 1;
        setRelayOne(r.idx, curOn ? 0 : 1);
      });
      (r.idx <= 8 ? low : high).appendChild(tile);
    });
  }

  function renderRelayMatrix() {
    let sum100 = 0, sum1k = 0, sum10k = 0, sum100k = 0;
    RELAY_WEIGHTS.forEach((r, i) => {
      const on = ((state.ctrlWord >> i) & 1) === 1;
      const tile = $(`relayTile-${r.idx}`);
      if (tile) {
        tile.classList.toggle("on", on);
        tile.querySelector(".r-state").textContent = on ? "旁路(ON)" : "串入(OFF)";
      }
      if (!on) {
        if (i < 4) sum100 += r.ohm;
        else if (i < 8) sum1k += r.ohm;
        else if (i < 12) sum10k += r.ohm;
        else sum100k += r.ohm;
      }
    });

    const setBar = (id, val, max, txt) => {
      const el = $(id);
      el.style.width = `${Math.max(12, Math.round((val / max) * 100))}%`;
      el.querySelector("span").textContent = txt;
    };
    setBar("bar100", sum100, 900, `${sum100}`);
    setBar("bar1k", sum1k, 9000, `${sum1k / 1000}k`);
    setBar("bar10k", sum10k, 90000, `${sum10k / 1000}k`);
    setBar("bar100k", sum100k, 400000, `${sum100k / 1000}k`);
  }

  /* ================= 通信日志渲染 ================= */
  function appendLog(entry) {
    state.logs.unshift(entry);
    if (state.logs.length > 300) state.logs.pop();
    renderLogs();
  }

  function renderLogs() {
    const filter = $("logFilter").value;
    const tbody = $("logTableBody");
    const rows = state.logs
      .filter((e) => filter === "ALL" || e.direction === filter)
      .slice(0, 120)
      .map((e) => {
        const stCls = e.status.startsWith("ERR") || e.status === "TIMEOUT" ? "st-err" : "st-ok";
        return `
          <tr>
            <td>${e.timestamp}</td>
            <td><span class="dir-badge dir-${e.direction}">${e.direction}</span></td>
            <td>${e.cmd_hex} ${e.cmd_name}</td>
            <td>${e.seq}</td>
            <td class="${stCls}">${e.status}</td>
            <td>${e.detail}</td>
            <td style="color:#9aa5b1">${e.raw_hex || "--"}</td>
          </tr>
        `;
      })
      .join("");
    tbody.innerHTML = rows || `<tr><td colspan="7" style="text-align:center;color:#64707d;padding:24px;">暂无通信日志</td></tr>`;
  }

  /* ================= Tauri 命令调用封装 ================= */
  async function callCmd(name, args = {}) {
    if (!invoke) {
      showToast("未检测到 Tauri 运行时环境", true);
      throw new Error("Tauri runtime unavailable");
    }
    try {
      return await invoke(name, args);
    } catch (err) {
      const msg = typeof err === "string" ? err : err?.message || String(err);
      showToast(msg, true);
      throw err;
    }
  }

  async function refreshPorts(discoveredList = null) {
    const ports = await callCmd("list_ports");
    if (Array.isArray(discoveredList)) {
      state.discoveredPorts = {};
      discoveredList.forEach((d) => {
        state.discoveredPorts[d.port_name] = d;
      });
    }

    const sel = $("portSelect");
    const prev = sel.value;
    sel.innerHTML = "";

    // 把主动握手确认的真实设备排在最前
    const sorted = [...ports].sort((a, b) => {
      const da = state.discoveredPorts[a.name] ? 1 : 0;
      const db = state.discoveredPorts[b.name] ? 1 : 0;
      if (da !== db) return db - da;
      if (a.is_pres_device !== b.is_pres_device) return b.is_pres_device ? 1 : -1;
      return a.name.localeCompare(b.name);
    });

    if (!sorted.length) {
      const opt = document.createElement("option");
      opt.value = "";
      opt.textContent = "未检测到串口（可点「扫描」或「仿真」）";
      sel.appendChild(opt);
      return;
    }

    sorted.forEach((p) => {
      const opt = document.createElement("option");
      opt.value = p.name;
      const disc = state.discoveredPorts[p.name];
      if (disc) {
        opt.textContent = `✓ [${disc.rtt_ms.toFixed(1)}ms] ${disc.label}`;
      } else {
        opt.textContent = (p.is_pres_device ? "★ " : "") + p.label;
      }
      sel.appendChild(opt);
    });

    const firstDisc = sorted.find((p) => state.discoveredPorts[p.name]);
    if (firstDisc) {
      sel.value = firstDisc.name;
    } else if (prev && sorted.some((p) => p.name === prev)) {
      sel.value = prev;
    }
  }

  async function autoScanDevices(silent = false) {
    if (state.scanning) return;
    state.scanning = true;
    const btn = $("btnAutoScan");
    const lbl = $("scanLabel");
    btn.classList.add("scanning");
    if (lbl) lbl.textContent = "扫描中";

    try {
      const found = await callCmd("scan_devices");
      await refreshPorts(found);

      if (found.length === 1) {
        const dev = found[0];
        $("portSelect").value = dev.port_name;
        if (!state.connected) {
          await connectOrDisconnect(false);
          showToast(`自动发现并连接 ${dev.port_name} (${dev.model_name} · ${dev.rtt_ms.toFixed(1)}ms)`);
        } else if (!silent) {
          showToast(`已确认在线设备 ${dev.port_name} (${dev.fw_version} · ${dev.rtt_ms.toFixed(1)}ms)`);
        }
      } else if (found.length > 1) {
        showToast(`发现 ${found.length} 台 ProgrammableRES 设备，请在下拉框选择连接`);
      } else if (!silent) {
        showToast("已完成全 COM 口协议探测，未发现 ProgrammableRES 设备", true);
      }
    } finally {
      state.scanning = false;
      btn.classList.remove("scanning");
      if (lbl) lbl.textContent = "扫描";
    }
  }

  async function syncAllAfterConnect() {
    const [info, res, cfg, sys] = await Promise.all([
      callCmd("cmd_get_dev_info"),
      callCmd("cmd_get_res"),
      callCmd("cmd_get_config"),
      callCmd("cmd_get_sys_status"),
    ]);

    // 默认开启主动事件上报
    try {
      const mask = await callCmd("cmd_set_event_mask", { mask: 1 });
      state.eventMask = mask;
      $("cfgEventPush").checked = (mask & 1) !== 0;
    } catch (_) {}

    if ($("hudUid")) $("hudUid").textContent = info.uid_hex.slice(-12);
    $("diagModel").textContent = info.model_name;
    $("diagVer").textContent = `FW v${info.fw_major}.${info.fw_minor}.${info.fw_patch} / Proto v${info.proto_major}.${info.proto_minor}`;
    $("diagUid").textContent = info.uid_hex;

    state.stepIdx = cfg.step_idx;
    applyConfigUI(cfg);
    applySysStatusUI(sys);
    applyResState(res, true);
    updateStepUI();
    startStatusPolling();
  }

  function applyConfigUI(cfg) {
    $("cfgStepIdx").value = String(cfg.step_idx);
    $("cfgBootMode").value = String(cfg.boot_mode);
    $("cfgInvert").value = String(cfg.invert_color);
    $("flashMetaText").textContent = `Flash 状态：${cfg.flash_valid ? "有效存档" : "出厂默认"} ｜ 已存阻值：${formatOhmShort(cfg.saved_ohm)} (${cfg.saved_ohm} Ω)`;
  }

  function applySysStatusUI(sys) {
    state.panelLocked = sys.panel_locked;
    state.eventMask = sys.event_mask;
    updatePanelLockUI();

    if ($("hudUptime")) $("hudUptime").textContent = formatUptime(sys.uptime_ms);
    $("diagSysClk").textContent = String(Math.round(sys.sysclk_hz / 1_000_000));
    const crcOk = sys.crc_selftest === 0x4b37;
    const crcHex = `0x${sys.crc_selftest.toString(16).toUpperCase().padStart(4, "0")}`;
    if ($("kpiCrc")) $("kpiCrc").textContent = crcHex;
    $("diagCrcStatus").textContent = crcOk ? "PASS" : "FAIL";
    $("diagCrcHex").textContent = crcHex.slice(2);
    $("diagFlash").textContent = `${sys.flash_dbank ? "双Bank 2KB" : "单Bank 4KB"} @ 0x${sys.storage_addr.toString(16).toUpperCase()}`;
    $("diagUsbBytes").textContent = `${sys.usb_rx_bytes} / ${sys.usb_tx_bytes} B`;
    $("diagDrops").textContent = `${sys.usb_rx_dropped} / ${sys.usb_tx_dropped} / ${sys.uart_rx_dropped}`;
  }

  function startStatusPolling() {
    clearInterval(state.statusTimer);
    state.statusTimer = setInterval(async () => {
      if (!state.connected) return;
      try {
        const sys = await invoke("cmd_get_sys_status");
        applySysStatusUI(sys);
      } catch (_) {}
    }, 3000);
  }

  async function connectOrDisconnect(simulated = false) {
    if (state.connected && !simulated) {
      stopSweep();
      clearInterval(state.statusTimer);
      await callCmd("disconnect_device");
      state.connected = false;
      state.simulated = false;
      updateConnectionUI();
      showToast("已断开设备连接");
      return;
    }

    const portName = $("portSelect").value;
    if (!simulated && !portName) {
      showToast("请先选择 USB 串口，或点击「仿真」体验", true);
      return;
    }

    const st = await callCmd("connect_device", {
      portName: simulated ? "VIRTUAL-SIM" : portName,
      baudrate: 115200,
      simulated,
    });
    state.connected = st.connected;
    state.simulated = st.simulated;
    state.portName = st.port_name;
    updateConnectionUI();
    await syncAllAfterConnect();
    showToast(simulated ? "已进入本地协议仿真模式" : `已连接 ${st.port_name}`);
  }

  async function setOhm(targetOhm) {
    if (!state.connected) {
      showToast("请先连接设备或点击「仿真」", true);
      return;
    }
    const res = await callCmd("cmd_set_res", { targetOhm });
    applyResState(res, true);
  }

  async function stepOhm(deltaOhm) {
    if (!state.connected) {
      showToast("请先连接设备或点击「仿真」", true);
      return;
    }
    const res = await callCmd("cmd_step_res", { deltaOhm });
    applyResState(res, true);
  }

  async function setRelayOne(relayIdx, val) {
    if (!state.connected) {
      showToast("请先连接设备或点击「仿真」", true);
      return;
    }
    const res = await callCmd("cmd_set_relay_one", { relayIdx, state: val });
    applyResState(res, true);
  }

  /* ================= 工步方案编排、持久化与执行引擎 ================= */
  function setEndActionUI(action) {
    state.endAction = action === "loop" ? "loop" : "keep_last";
    document.querySelectorAll("#endActionControl .seg-btn").forEach((b) => {
      b.classList.toggle("active", b.dataset.end === state.endAction);
    });
    $("loopCountRow").style.display = state.endAction === "loop" ? "flex" : "none";
  }

  function buildCurrentRecipePayload() {
    const id = state.activeRecipeId || `recipe_${Date.now()}`;
    return {
      schema_version: 1,
      id,
      name: $("recipeName").value.trim() || "未命名工步方案",
      description: "",
      end_action: state.endAction,
      loop_count: Math.max(0, Number($("recipeLoopCount").value) || 0),
      lock_panel: $("sweepLockPanel").checked,
      updated_at: "",
      steps: state.sweepPoints.map((p, idx) => ({
        name: (p.name || `工步 ${idx + 1}`).trim(),
        ohm: p.ohm,
        hold_ms: Math.max(20, Number(p.hold_ms) || 500),
      })),
    };
  }

  function loadRecipeIntoEditor(recipe) {
    stopSweep();
    state.activeRecipeId = recipe.id || `recipe_${Date.now()}`;
    $("recipeName").value = recipe.name || "未命名工步方案";
    setEndActionUI(recipe.end_action || "keep_last");
    $("recipeLoopCount").value = String(recipe.loop_count || 0);
    $("sweepLockPanel").checked = recipe.lock_panel !== false;
    state.sweepPoints = (recipe.steps || []).map((st, idx) => ({
      name: st.name || `工步 ${idx + 1}`,
      ohm: Math.min(500000, Math.max(100, Math.round((Number(st.ohm) || 1000) / 100) * 100)),
      hold_ms: Math.max(20, Number(st.hold_ms) || 500),
      status: "待执行",
    }));
    state.sweepIndex = -1;
    renderSavedRecipesList();
    renderSweepTable();
  }

  async function refreshSavedRecipes(selectId = null) {
    const list = await callCmd("list_saved_recipes");
    state.savedRecipes = list || [];
    $("savedRecipeCount").textContent = `${state.savedRecipes.length} 个`;
    if (selectId) {
      const target = state.savedRecipes.find((r) => r.id === selectId);
      if (target) loadRecipeIntoEditor(target);
    } else if (!state.activeRecipeId && state.savedRecipes.length > 0) {
      loadRecipeIntoEditor(state.savedRecipes[0]);
    } else {
      renderSavedRecipesList();
    }
  }

  function renderSavedRecipesList() {
    const box = $("savedRecipeList");
    if (!state.savedRecipes.length) {
      box.innerHTML = `<div class="text-muted" style="padding:12px;text-align:center;">暂无已保存方案</div>`;
      return;
    }
    box.innerHTML = state.savedRecipes
      .map((r) => {
        const active = r.id === state.activeRecipeId;
        const totalMs = (r.steps || []).reduce((acc, s) => acc + (s.hold_ms || 0), 0);
        const endTxt = r.end_action === "loop" ? (r.loop_count > 0 ? `循环${r.loop_count}轮` : "无限循环") : "保留末步";
        return `
          <div class="recipe-item ${active ? "active" : ""}" data-id="${r.id}">
            <div class="recipe-item-info">
              <strong>${r.name}</strong>
              <small>${(r.steps || []).length} 步 · ${(totalMs / 1000).toFixed(1)}s · ${endTxt}</small>
            </div>
            <button class="recipe-del-btn" data-del="${r.id}" title="删除方案">✕</button>
          </div>
        `;
      })
      .join("");

    box.querySelectorAll(".recipe-item").forEach((el) => {
      el.addEventListener("click", (e) => {
        if (e.target.closest(".recipe-del-btn")) return;
        const rec = state.savedRecipes.find((r) => r.id === el.dataset.id);
        if (rec) loadRecipeIntoEditor(rec);
      });
    });

    box.querySelectorAll(".recipe-del-btn").forEach((btn) => {
      btn.addEventListener("click", async (e) => {
        e.stopPropagation();
        const id = btn.dataset.del;
        await callCmd("delete_recipe", { id });
        if (state.activeRecipeId === id) state.activeRecipeId = "";
        await refreshSavedRecipes();
        showToast("已删除工步方案");
      });
    });
  }

  function renderStepProfileSvg() {
    const svg = $("stepProfileSvg");
    const pts = state.sweepPoints;
    if (!pts.length) {
      svg.innerHTML = `<text x="380" y="62" fill="#64707d" font-size="12" text-anchor="middle">请点击「+ 新增工步」或「批量生成追加」创建工步序列</text>`;
      return;
    }

    const totalMs = Math.max(1, pts.reduce((acc, p) => acc + p.hold_ms, 0));
    const maxOhm = Math.max(1000, ...pts.map((p) => p.ohm));
    const minOhm = Math.min(...pts.map((p) => p.ohm));
    const lo = Math.max(0, minOhm - (maxOhm - minOhm) * 0.15);
    const hi = maxOhm + Math.max(500, (maxOhm - minOhm) * 0.12);

    const w = 760, h = 116, padX = 16, padY = 14;
    const innerW = w - padX * 2;
    const innerH = h - padY * 2;

    let accMs = 0;
    let pathD = "";
    let areaD = "";
    let highlightRect = "";
    let nodes = "";

    pts.forEach((p, idx) => {
      const x1 = padX + (accMs / totalMs) * innerW;
      accMs += p.hold_ms;
      const x2 = padX + (accMs / totalMs) * innerW;
      const y = padY + innerH - ((p.ohm - lo) / Math.max(1, hi - lo)) * innerH;

      pathD += idx === 0 ? `M${x1.toFixed(1)},${y.toFixed(1)} L${x2.toFixed(1)},${y.toFixed(1)}` : ` L${x1.toFixed(1)},${y.toFixed(1)} L${x2.toFixed(1)},${y.toFixed(1)}`;
      if (idx === state.sweepIndex) {
        highlightRect = `<rect x="${x1.toFixed(1)}" y="4" width="${Math.max(4, x2 - x1).toFixed(1)}" height="${h - 8}" fill="rgba(45,196,130,0.22)" stroke="#3ee29b" stroke-width="1" />`;
      }
      nodes += `<circle cx="${x1.toFixed(1)}" cy="${y.toFixed(1)}" r="${idx === state.sweepIndex ? 4.5 : 2.8}" fill="${idx === state.sweepIndex ? "#3ee29b" : "#38bdf8"}" />`;
    });

    areaD = `${pathD} L${(w - padX).toFixed(1)},${h - padY} L${padX},${h - padY} Z`;
    svg.innerHTML = `
      <defs>
        <linearGradient id="stepGrad" x1="0" y1="0" x2="0" y2="1">
          <stop offset="0%" stop-color="#2dc482" stop-opacity="0.38" />
          <stop offset="100%" stop-color="#2dc482" stop-opacity="0.03" />
        </linearGradient>
      </defs>
      <line x1="${padX}" y1="${h - padY}" x2="${w - padX}" y2="${h - padY}" stroke="#28313a" stroke-width="1" />
      <path d="${areaD}" fill="url(#stepGrad)" />
      ${highlightRect}
      <path d="${pathD}" fill="none" stroke="#3ee29b" stroke-width="2" />
      ${nodes}
    `;
  }

  function batchGenerateSteps(appendMode) {
    const start = Math.max(100, Math.min(500000, Math.round(Number($("sweepStart").value) / 100) * 100));
    const end = Math.max(100, Math.min(500000, Math.round(Number($("sweepEnd").value) / 100) * 100));
    const step = Math.max(100, Math.round(Number($("sweepStep").value) / 100) * 100);
    const holdMs = Math.max(20, Number($("sweepDwell").value) || 500);

    const pts = [];
    const dir = end >= start ? 1 : -1;
    for (let v = start; dir > 0 ? v <= end : v >= end; v += dir * step) {
      pts.push({
        name: `扫描 ${formatOhmShort(v)}`,
        ohm: v,
        hold_ms: holdMs,
        status: "待执行",
      });
      if (pts.length >= 200) break;
    }

    if (appendMode) {
      state.sweepPoints = state.sweepPoints.concat(pts);
    } else {
      state.sweepPoints = pts;
      state.sweepIndex = -1;
    }
    renderSweepTable();
    showToast(`已${appendMode ? "追加" : "生成"} ${pts.length} 个工步`);
  }

  function renderSweepTable() {
    const tbody = $("sweepTableBody");
    const totalMs = state.sweepPoints.reduce((acc, p) => acc + p.hold_ms, 0);
    $("sweepTotalTime").textContent = `共 ${state.sweepPoints.length} 步 ｜ 单轮 ${(totalMs / 1000).toFixed(2)} s`;

    if (!state.sweepPoints.length) {
      tbody.innerHTML = `<tr><td colspan="7" style="text-align:center;color:#64707d;padding:22px;">暂无工步，请点击「+ 新增工步」或「批量生成追加」</td></tr>`;
    } else {
      tbody.innerHTML = state.sweepPoints
        .map((p, idx) => {
          const active = idx === state.sweepIndex;
          const code = Math.round((p.ohm - 100) / 100);
          const stCls = active ? "text-emerald" : p.status === "已完成" ? "st-ok" : "text-muted";
          const stTxt = active ? (state.sweepRunning ? "● 保持中" : "● 当前步") : p.status;
          return `
            <tr data-idx="${idx}" style="${active ? "background:rgba(45,196,130,0.14)" : ""}">
              <td style="font-family:var(--font-mono)">#${idx + 1}</td>
              <td><input class="step-cell-input step-in-name" data-idx="${idx}" value="${String(p.name || "").replace(/"/g, "&quot;")}" /></td>
              <td><input class="step-cell-input mono step-in-ohm" data-idx="${idx}" value="${p.ohm}" /></td>
              <td style="font-family:var(--font-mono);color:#9aa5b1">${String(code).padStart(4, "0")}</td>
              <td><input class="step-cell-input mono step-in-hold" type="number" min="20" step="50" data-idx="${idx}" value="${p.hold_ms}" /></td>
              <td class="${stCls}">${stTxt}</td>
              <td>
                <div class="row-ops">
                  <button class="row-op-btn" data-op="up" data-idx="${idx}" title="上移">▲</button>
                  <button class="row-op-btn" data-op="down" data-idx="${idx}" title="下移">▼</button>
                  <button class="row-op-btn" data-op="dup" data-idx="${idx}" title="复制">⧉</button>
                  <button class="row-op-btn del" data-op="del" data-idx="${idx}" title="删除">✕</button>
                </div>
              </td>
            </tr>
          `;
        })
        .join("");

      // 绑定行内编辑与行操作
      tbody.querySelectorAll(".step-in-name").forEach((inp) => {
        inp.addEventListener("change", () => {
          const i = Number(inp.dataset.idx);
          state.sweepPoints[i].name = inp.value.trim() || `工步 ${i + 1}`;
        });
      });
      tbody.querySelectorAll(".step-in-ohm").forEach((inp) => {
        inp.addEventListener("change", () => {
          const i = Number(inp.dataset.idx);
          const parsed = parseOhmInput(inp.value);
          if (parsed === null) {
            inp.value = String(state.sweepPoints[i].ohm);
            return showToast("阻值无效，已还原（范围 100 ~ 500000 Ω）", true);
          }
          state.sweepPoints[i].ohm = parsed;
          renderSweepTable();
        });
      });
      tbody.querySelectorAll(".step-in-hold").forEach((inp) => {
        inp.addEventListener("change", () => {
          const i = Number(inp.dataset.idx);
          state.sweepPoints[i].hold_ms = Math.max(20, Math.round(Number(inp.value) || 500));
          renderSweepTable();
        });
      });
      tbody.querySelectorAll(".row-op-btn").forEach((btn) => {
        btn.addEventListener("click", () => {
          const i = Number(btn.dataset.idx);
          const op = btn.dataset.op;
          if (op === "up" && i > 0) {
            [state.sweepPoints[i - 1], state.sweepPoints[i]] = [state.sweepPoints[i], state.sweepPoints[i - 1]];
          } else if (op === "down" && i < state.sweepPoints.length - 1) {
            [state.sweepPoints[i + 1], state.sweepPoints[i]] = [state.sweepPoints[i], state.sweepPoints[i + 1]];
          } else if (op === "dup") {
            state.sweepPoints.splice(i + 1, 0, { ...state.sweepPoints[i], status: "待执行" });
          } else if (op === "del") {
            state.sweepPoints.splice(i, 1);
            if (state.sweepIndex >= state.sweepPoints.length) state.sweepIndex = -1;
          }
          renderSweepTable();
        });
      });
    }

    const done = Math.max(0, state.sweepIndex + 1);
    const total = state.sweepPoints.length;
    $("sweepStepCounter").textContent = `${done} / ${total}`;
    $("sweepBarFill").style.width = total ? `${(done / total) * 100}%` : "0%";
    renderStepProfileSvg();
  }

  function switchView(viewName) {
    if (!$(`view-${viewName}`)) return;
    document.querySelectorAll(".nav-item").forEach((b) => {
      b.classList.toggle("active", b.dataset.view === viewName);
    });
    document.querySelectorAll(".view").forEach((v) => v.classList.remove("active"));
    state.activeView = viewName;
    $(`view-${viewName}`).classList.add("active");
    if (topology3d) {
      topology3d.setActive(state.topologyMode === "3d" && state.activeView === "control");
    }
  }

  function update3dSweepHud(remainMs = null) {
    const hud = $("pcb3dSweepHud");
    if (!hud) return;

    const hasActive = state.sweepRunning || state.sweepIndex >= 0;
    hud.classList.toggle("visible", hasActive);
    hud.classList.toggle("paused", !state.sweepRunning && state.sweepIndex >= 0);
    if (!hasActive) return;

    const total = state.sweepPoints.length;
    const idx = Math.max(0, state.sweepIndex);
    const pt = state.sweepPoints[idx];
    const done = Math.min(total, idx + 1);

    if ($("hudSweepTitle")) {
      $("hudSweepTitle").textContent = state.sweepRunning ? "工步联动运行中" : "工步已暂停";
    }
    if ($("hudSweepStep") && pt) {
      $("hudSweepStep").textContent = `#${done}/${total} · ${formatOhmShort(pt.ohm)}`;
    }
    if ($("hudSweepBarFill")) {
      $("hudSweepBarFill").style.width = total ? `${(done / total) * 100}%` : "0%";
    }
    if ($("hudSweepMeta")) {
      const remTxt =
        state.sweepRunning && remainMs !== null
          ? `剩余 ${remainMs} ms`
          : state.sweepRunning
          ? "切换中..."
          : pt?.name || "等待继续";
      $("hudSweepMeta").textContent = `${remTxt} · 第 ${Math.max(1, state.sweepRound)} 轮`;
    }
    if ($("btnHudSweepPause")) {
      $("btnHudSweepPause").textContent = state.sweepRunning ? "暂停" : "继续";
    }
  }

  async function executeSweepStep(idx) {
    if (idx < 0 || idx >= state.sweepPoints.length) return;
    state.sweepIndex = idx;
    const pt = state.sweepPoints[idx];
    pt.status = "保持中";
    renderSweepTable();
    update3dSweepHud(pt.hold_ms);
    await setOhm(pt.ohm);
  }

  function updateCountdownUI() {
    if (!state.sweepRunning || state.sweepIndex < 0) return;
    const remain = Math.max(0, state.sweepStepDeadline - Date.now());
    $("sweepRemainText").textContent = `保持剩余：${remain} ms`;
    update3dSweepHud(remain);
  }

  async function startSweep() {
    if (!state.connected) {
      showToast("请先连接设备后再启动工步", true);
      return;
    }
    if (!state.sweepPoints.length) {
      showToast("请先添加至少 1 个工步", true);
      return;
    }
    if (state.sweepRunning) {
      pauseSweep();
      return;
    }

    state.sweepRunning = true;
    if (state.sweepIndex < 0) {
      state.sweepRound = 1;
      state.sweepPoints.forEach((p) => (p.status = "待执行"));
    }
    $("btnSweepPlay").classList.add("running");
    $("btnSweepPlay").textContent = "⏸";
    $("btnRunSweep").textContent = "⏸ 暂停工步";
    $("sweepStatusText").textContent = "工步运行中...";
    update3dSweepHud();

    // 若勾选联动观看且当前在工步编辑页，自动跳转至 3D 运行页实时观看继电器动作
    if (state.activeView === "sweep" && $("sweepFollow3d")?.checked) {
      switchView("control");
    }

    if ($("sweepLockPanel").checked && !state.panelLocked) {
      try {
        state.panelLocked = await callCmd("cmd_set_panel_lock", { locked: true });
        updatePanelLockUI();
      } catch (_) {}
    }

    clearInterval(state.sweepCountdownTimer);
    state.sweepCountdownTimer = setInterval(updateCountdownUI, 60);

    const runNext = async () => {
      if (!state.sweepRunning) return;
      if (state.sweepIndex >= 0 && state.sweepPoints[state.sweepIndex]) {
        state.sweepPoints[state.sweepIndex].status = "已完成";
      }

      let nextIdx = state.sweepIndex + 1;
      if (nextIdx >= state.sweepPoints.length) {
        const maxLoops = Math.max(0, Number($("recipeLoopCount").value) || 0);
        const shouldLoop =
          state.endAction === "loop" && (maxLoops === 0 || state.sweepRound < maxLoops);

        if (shouldLoop) {
          state.sweepRound += 1;
          state.sweepPoints.forEach((p) => (p.status = "待执行"));
          nextIdx = 0;
        } else {
          // 结束：保留最后一步输出状态（不复位阻值）
          finishSweepKeepLast();
          return;
        }
      }

      const maxLoops = Math.max(0, Number($("recipeLoopCount").value) || 0);
      $("sweepRoundText").textContent =
        state.endAction === "loop"
          ? `轮次：第 ${state.sweepRound} 轮${maxLoops > 0 ? ` / ${maxLoops}` : " (循环)"}`
          : "轮次：单次执行";

      try {
        await executeSweepStep(nextIdx);
      } catch (_) {
        pauseSweep();
        return;
      }

      const holdMs = state.sweepPoints[nextIdx]?.hold_ms || 500;
      state.sweepStepDeadline = Date.now() + holdMs;
      updateCountdownUI();
      state.sweepTimer = setTimeout(runNext, holdMs);
    };

    runNext();
  }

  function finishSweepKeepLast() {
    state.sweepRunning = false;
    clearTimeout(state.sweepTimer);
    clearInterval(state.sweepCountdownTimer);
    $("btnSweepPlay").classList.remove("running");
    $("btnSweepPlay").textContent = "▶";
    $("btnRunSweep").textContent = "▶ 启动工步";
    $("sweepStatusText").textContent = `已完成（保持末步 ${formatOhmShort(state.ohm)}）`;
    $("sweepRemainText").textContent = "保持中（常驻）";
    renderSweepTable();
    const hud = $("pcb3dSweepHud");
    if (hud) hud.classList.remove("visible", "paused");
    showToast(`工步执行完成，已保留最后一步状态：${formatOhmShort(state.ohm)}`);
  }

  function pauseSweep() {
    state.sweepRunning = false;
    clearTimeout(state.sweepTimer);
    clearInterval(state.sweepCountdownTimer);
    $("btnSweepPlay").classList.remove("running");
    $("btnSweepPlay").textContent = "▶";
    $("btnRunSweep").textContent = "▶ 继续工步";
    $("sweepStatusText").textContent = "已暂停";
    update3dSweepHud();
  }

  async function stopSweep() {
    state.sweepRunning = false;
    clearTimeout(state.sweepTimer);
    clearInterval(state.sweepCountdownTimer);
    state.sweepIndex = -1;
    state.sweepRound = 0;
    state.sweepPoints.forEach((p) => (p.status = "待执行"));
    $("btnSweepPlay").classList.remove("running");
    $("btnSweepPlay").textContent = "▶";
    $("btnRunSweep").textContent = "▶ 启动工步";
    $("sweepStatusText").textContent = "就绪 — 等待启动";
    $("sweepRoundText").textContent = "轮次：--";
    $("sweepRemainText").textContent = "保持剩余：--";
    renderSweepTable();
    update3dSweepHud();
  }

  /* ================= 事件绑定 ================= */
  function bindEvents() {
    // 侧边导航切换
    document.querySelectorAll(".nav-item").forEach((btn) => {
      btn.addEventListener("click", () => switchView(btn.dataset.view));
    });

    // 3D 工步联动浮条快捷按钮
    if ($("btnHudSweepPause")) {
      $("btnHudSweepPause").addEventListener("click", startSweep);
    }
    if ($("btnHudSweepStop")) {
      $("btnHudSweepStop").addEventListener("click", stopSweep);
    }
    if ($("btnHudBackSweep")) {
      $("btnHudBackSweep").addEventListener("click", () => switchView("sweep"));
    }

    // 3D 机位预设切换
    document.querySelectorAll(".topo-chip[data-cam]").forEach((chip) => {
      chip.addEventListener("click", () => {
        document.querySelectorAll(".topo-chip[data-cam]").forEach((c) => c.classList.remove("active"));
        chip.classList.add("active");
        if (topology3d) topology3d.setPreset(chip.dataset.cam);
      });
    });

    // 顶栏连接/自动扫描控制
    $("btnAutoScan").addEventListener("click", () => autoScanDevices(false));
    $("btnConnect").addEventListener("click", () => connectOrDisconnect(false));
    $("btnSimConnect").addEventListener("click", () => connectOrDisconnect(true));

    // 顶栏全局滑条 (松手/变化防抖下发)
    let sliderTimer = null;
    $("topOhmSlider").addEventListener("input", (e) => {
      const val = Number(e.target.value);
      $("topPctText").textContent = `${(((val - 100) / 499900) * 100).toFixed(1)}%`;
      clearTimeout(sliderTimer);
      sliderTimer = setTimeout(() => {
        if (state.connected) setOhm(val);
      }, 80);
    });

    // 面板锁定
    $("btnPanelLock").addEventListener("click", async () => {
      if (!state.connected) return showToast("请先连接设备", true);
      state.panelLocked = await callCmd("cmd_set_panel_lock", { locked: !state.panelLocked });
      updatePanelLockUI();
      showToast(state.panelLocked ? "前面板 EC11 已锁定" : "前面板 EC11 已解锁");
    });

    // 快捷保存/载入/Ping
    const doSaveFlash = async () => {
      if (!state.connected) return showToast("请先连接设备", true);
      const saved = await callCmd("cmd_flash_save");
      showToast(`已写入 Flash：${formatOhmShort(saved)}`);
      const cfg = await callCmd("cmd_get_config");
      applyConfigUI(cfg);
    };
    const doLoadFlash = async () => {
      if (!state.connected) return showToast("请先连接设备", true);
      const cfg = await callCmd("cmd_flash_load");
      applyConfigUI(cfg);
      const res = await callCmd("cmd_get_res");
      applyResState(res, true);
      showToast(`已从 Flash 载入：${formatOhmShort(res.actual_ohm)}`);
    };

    $("btnQuickSave").addEventListener("click", doSaveFlash);
    $("btnQuickLoad").addEventListener("click", doLoadFlash);

    $("btnPing").addEventListener("click", async () => {
      if (!state.connected) return showToast("请先连接设备", true);
      const r = await callCmd("cmd_ping");
      $("pingBadge").textContent = `${r.rtt_ms.toFixed(1)}ms`;
      showToast(`链路正常 · RTT ${r.rtt_ms.toFixed(2)} ms`);
    });

    if ($("btnThemeToggle")) {
      $("btnThemeToggle").addEventListener("click", () => {
        applyTheme(state.theme === "dark" ? "light" : "dark");
      });
    }

    // 经典阻值快捷直达
    document.querySelectorAll(".classic-preset-btn").forEach((b) => {
      b.addEventListener("click", () => {
        updateKnobVisual(Number(b.dataset.preset), 24);
        setOhm(Number(b.dataset.preset));
      });
    });

    // 4 档步进胶囊选择
    document.querySelectorAll(".step-pill").forEach((btn) => {
      btn.addEventListener("click", () => {
        state.stepIdx = Number(btn.dataset.stepIdx);
        updateStepUI();
      });
    });

    // 点击数字位切换步进
    document.querySelectorAll(".digit-cell").forEach((el) => {
      el.addEventListener("click", () => {
        state.stepIdx = Number(el.dataset.step);
        updateStepUI();
      });
    });

    // 步进加减与中心切换
    $("btnCycleStep").addEventListener("click", (e) => {
      e.stopPropagation();
      state.stepIdx = (state.stepIdx + 1) % 4;
      updateStepUI();
    });
    $("btnStepDec").addEventListener("click", () => {
      updateKnobVisual(state.ohm, -18);
      stepOhm(-STEP_VALUES[state.stepIdx]);
    });
    $("btnStepInc").addEventListener("click", () => {
      updateKnobVisual(state.ohm, 18);
      stepOhm(STEP_VALUES[state.stepIdx]);
    });

    // 旋钮与读数区：滚轮控制 + 拖拽旋转 + 键盘上下调节
    const onKnobWheel = (e) => {
      e.preventDefault();
      const dir = e.deltaY < 0 ? 1 : -1;
      nudgeByKnob(dir);
    };
    const resKnob = $("resKnob");
    const knobStage = $("knobStage");
    const readoutCard = document.querySelector(".clean-readout-card");
    if (knobStage) knobStage.addEventListener("wheel", onKnobWheel, { passive: false });
    if (readoutCard) readoutCard.addEventListener("wheel", onKnobWheel, { passive: false });

    if (resKnob) {
      let dragging = false;
      let lastY = 0;
      let accum = 0;

      resKnob.addEventListener("pointerdown", (e) => {
        if (e.target.closest("#btnCycleStep")) return;
        dragging = true;
        lastY = e.clientY;
        accum = 0;
        resKnob.classList.add("dragging");
        resKnob.setPointerCapture(e.pointerId);
      });
      resKnob.addEventListener("pointermove", (e) => {
        if (!dragging) return;
        const dy = lastY - e.clientY;
        lastY = e.clientY;
        accum += dy;
        const detentPx = 14;
        while (Math.abs(accum) >= detentPx) {
          const dir = accum > 0 ? 1 : -1;
          accum -= dir * detentPx;
          nudgeByKnob(dir);
        }
      });
      const endDrag = () => {
        if (!dragging) return;
        dragging = false;
        resKnob.classList.remove("dragging");
      };
      resKnob.addEventListener("pointerup", endDrag);
      resKnob.addEventListener("pointercancel", endDrag);
      resKnob.addEventListener("keydown", (e) => {
        if (e.key === "ArrowUp" || e.key === "ArrowRight") {
          e.preventDefault();
          nudgeByKnob(1);
        } else if (e.key === "ArrowDown" || e.key === "ArrowLeft") {
          e.preventDefault();
          nudgeByKnob(-1);
        }
      });
    }

    // 精确输入下发
    $("btnApplyOhm").addEventListener("click", () => {
      const val = parseOhmInput($("inputTargetOhm").value);
      if (val === null) return showToast("请输入合法阻值（如 25.5k 或 25500）", true);
      setOhm(val);
    });
    $("inputTargetOhm").addEventListener("keydown", (e) => {
      if (e.key === "Enter") $("btnApplyOhm").click();
    });

    if ($("btnApplyCode")) {
      $("btnApplyCode").addEventListener("click", async () => {
        if (!state.connected) return showToast("请先连接设备", true);
        const code = Math.max(0, Math.min(4999, Number($("inputTargetCode").value) || 0));
        const res = await callCmd("cmd_set_code", { code });
        applyResState(res, true);
      });
    }

    // 4 级十进制分位步进
    document.querySelectorAll(".step-btn").forEach((btn) => {
      btn.addEventListener("click", () => stepOhm(Number(btn.dataset.delta)));
    });

    // 继电器控制字直写
    $("btnApplyWord").addEventListener("click", async () => {
      if (!state.connected) return showToast("请先连接设备", true);
      const txt = $("inputRelayWord").value.trim().replace(/^0x/i, "");
      const word = parseInt(txt, 16);
      if (!Number.isFinite(word) || word < 0 || word > 0x7fff) {
        return showToast("控制字必须在 0x0000 ~ 0x7FFF 之间", true);
      }
      const res = await callCmd("cmd_set_relay_word", { ctrlWord: word });
      applyResState(res, true);
    });
    $("btnAllBypass").addEventListener("click", async () => {
      if (!state.connected) return showToast("请先连接设备", true);
      const res = await callCmd("cmd_set_relay_word", { ctrlWord: 0x7fff });
      applyResState(res, true);
    });
    $("btnAllSeries").addEventListener("click", async () => {
      if (!state.connected) return showToast("请先连接设备", true);
      const res = await callCmd("cmd_set_relay_word", { ctrlWord: 0x0000 });
      applyResState(res, true);
    });

    // 工步方案管理 & 编排
    document.querySelectorAll("#endActionControl .seg-btn").forEach((btn) => {
      btn.addEventListener("click", () => setEndActionUI(btn.dataset.end));
    });

    $("btnAddStep").addEventListener("click", () => {
      const last = state.sweepPoints[state.sweepPoints.length - 1];
      const nextOhm = last ? Math.min(500000, last.ohm + 1000) : 1000;
      state.sweepPoints.push({
        name: `工步 ${state.sweepPoints.length + 1}`,
        ohm: nextOhm,
        hold_ms: last ? last.hold_ms : 1000,
        status: "待执行",
      });
      renderSweepTable();
    });

    $("btnToggleBatch").addEventListener("click", () => {
      const bar = $("batchGenBar");
      bar.style.display = bar.style.display === "none" ? "flex" : "none";
    });
    $("btnGenSweepReplace").addEventListener("click", () => batchGenerateSteps(false));
    $("btnGenSweepAppend").addEventListener("click", () => batchGenerateSteps(true));
    $("btnClearSteps").addEventListener("click", () => {
      stopSweep();
      state.sweepPoints = [];
      renderSweepTable();
    });

    $("btnRecipeNew").addEventListener("click", () => {
      loadRecipeIntoEditor({
        id: `recipe_${Date.now()}`,
        name: `工步方案 ${state.savedRecipes.length + 1}`,
        end_action: "keep_last",
        loop_count: 0,
        lock_panel: true,
        steps: [
          { name: "初始 1kΩ", ohm: 1000, hold_ms: 1000 },
          { name: "目标 10kΩ", ohm: 10000, hold_ms: 1000 },
        ],
      });
      showToast("已新建空白工步方案");
    });

    $("btnRecipeSave").addEventListener("click", async () => {
      const saved = await callCmd("save_recipe", { recipe: buildCurrentRecipePayload() });
      state.activeRecipeId = saved.id;
      await refreshSavedRecipes(saved.id);
      showToast(`方案「${saved.name}」已保存到本地`);
    });

    $("btnRecipeExportJson").addEventListener("click", async () => {
      const savedPath = await callCmd("export_recipe_file", {
        recipe: buildCurrentRecipePayload(),
        format: "json",
      });
      if (savedPath) showToast(`已导出 JSON: ${savedPath}`);
    });

    $("btnRecipeExportCsv").addEventListener("click", async () => {
      const savedPath = await callCmd("export_recipe_file", {
        recipe: buildCurrentRecipePayload(),
        format: "csv",
      });
      if (savedPath) showToast(`已导出 CSV: ${savedPath}`);
    });

    $("btnRecipeImport").addEventListener("click", async () => {
      const imported = await callCmd("import_recipe_file");
      if (!imported) return;
      loadRecipeIntoEditor(imported);
      showToast(`已导入工步方案「${imported.name}」（共 ${imported.steps.length} 步），可点击保存加入本地库`);
    });

    $("btnRecipeFolder").addEventListener("click", async () => {
      const dir = await callCmd("open_recipes_folder");
      showToast(`已打开方案目录: ${dir}`);
    });

    $("btnRunSweep").addEventListener("click", startSweep);
    $("btnSweepPlay").addEventListener("click", startSweep);
    $("btnStopSweep").addEventListener("click", stopSweep);
    $("btnSweepStop").addEventListener("click", stopSweep);
    $("btnSweepPrev").addEventListener("click", () => {
      if (state.sweepPoints.length) executeSweepStep(Math.max(0, state.sweepIndex - 1));
    });
    $("btnSweepNext").addEventListener("click", () => {
      if (state.sweepPoints.length) executeSweepStep(Math.min(state.sweepPoints.length - 1, state.sweepIndex + 1));
    });

    // 配置页
    const saveConfig = async (persist) => {
      if (!state.connected) return showToast("请先连接设备", true);
      const cfg = await callCmd("cmd_set_config", {
        stepIdx: Number($("cfgStepIdx").value),
        bootMode: Number($("cfgBootMode").value),
        invertColor: Number($("cfgInvert").value),
        persist,
      });
      state.stepIdx = cfg.step_idx;
      updateStepUI();
      applyConfigUI(cfg);
      showToast(persist ? "配置已应用并保存到 Flash" : "配置已应用到 RAM");
    };
    $("btnSaveCfgRam").addEventListener("click", () => saveConfig(false));
    $("btnSaveCfgFlash").addEventListener("click", () => saveConfig(true));
    $("btnFactoryReset").addEventListener("click", async () => {
      if (!state.connected) return showToast("请先连接设备", true);
      const cfg = await callCmd("cmd_factory_reset");
      state.stepIdx = cfg.step_idx;
      updateStepUI();
      applyConfigUI(cfg);
      const res = await callCmd("cmd_get_res");
      applyResState(res, true);
      showToast("已恢复出厂默认配置 (1.0 kΩ)");
    });

    $("cfgEventPush").addEventListener("change", async (e) => {
      if (!state.connected) return;
      const mask = e.target.checked ? 1 : 0;
      state.eventMask = await callCmd("cmd_set_event_mask", { mask });
      showToast(mask ? "已开启设备主动事件推送" : "已关闭设备主动事件推送");
    });

    $("btnRefreshDiag").addEventListener("click", async () => {
      if (!state.connected) return showToast("请先连接设备", true);
      const sys = await callCmd("cmd_get_sys_status");
      applySysStatusUI(sys);
      showToast("系统诊断信息已刷新");
    });

    // 日志页与原始帧发送
    $("logFilter").addEventListener("change", renderLogs);
    $("btnClearLogs").addEventListener("click", () => {
      state.logs = [];
      renderLogs();
    });
    $("btnSendRaw").addEventListener("click", async () => {
      if (!state.connected) return showToast("请先连接设备", true);
      const cmd = parseInt($("rawCmdHex").value.trim(), 16);
      if (!Number.isFinite(cmd) || cmd < 0 || cmd > 255) {
        return showToast("请输入有效的 1 字节十六进制命令字", true);
      }
      const respHex = await callCmd("cmd_raw_hex", {
        cmd,
        payloadHex: $("rawPayloadHex").value,
      });
      showToast(`应答载荷: ${respHex || "(空)"}`);
    });
  }

  function init3dViewer() {
    if (topology3d || !window.RealPcbViewer3D) return;
    topology3d = new window.RealPcbViewer3D(
      $("topology3dCanvas"),
      $("topology3dTooltip"),
      $("pcb3dLoading"),
      {
        relayWeights: RELAY_WEIGHTS,
        onToggleRelay: (idx, nextState) => setRelayOne(idx, nextState),
      }
    );
    topology3d.setState({
      ctrlWord: state.ctrlWord,
      ohm: state.ohm,
      connected: state.connected,
    });
    if (typeof topology3d.setTheme === "function") {
      topology3d.setTheme(state.theme);
    }
  }

  /* ================= 初始化 ================= */
  async function init() {
    applyTheme(state.theme);
    buildRelayGridOnce();
    init3dViewer();
    window.addEventListener("pcb3d-ready", init3dViewer);
    bindEvents();
    applyResState({ actual_ohm: 500000, code: 4999, ctrl_word: 0x0000, on_count: 0 }, false);
    updateStepUI();
    updateConnectionUI();
    renderLogs();

    if (listen) {
      await listen("comm-log", (e) => appendLog(e.payload));
      await listen("device-res-changed", (e) => {
        const evt = e.payload;
        applyResState(evt, true);
        showToast(`[${evt.source_name}] 阻值已同步: ${formatOhmShort(evt.actual_ohm)}`);
      });
      await listen("device-disconnected", (e) => {
        stopSweep();
        clearInterval(state.statusTimer);
        state.connected = false;
        state.simulated = false;
        updateConnectionUI();
        showToast(e.payload || "USB 设备已断开", true);
      });
    }

    if (invoke) {
      await refreshSavedRecipes();
      await autoScanDevices(true);
    }
  }

  window.addEventListener("DOMContentLoaded", init);
})();
