// ProgrammableRES Studio — Three.js 真实 3D PCB CAD 模型数字孪生渲染器
// 加载由原始 3D_PCB1_2026-12-14.step 转换的高保真 models/pcb.glb：
//   - 真实原板全部 3D 元件与材质 + 三点工业 PBR 灯光 + OrbitControls 平滑交互
//   - 自动绑定全部 15 颗真实继电器节点 (RLY1..RLY15)：旁路(ON) 亮翡翠绿自发光与顶部指示灯，串入(OFF) 保持原板金黄
//   - Raycaster 精确拾取 3D 继电器实体，悬停浮窗提示，点击直接切换通断
//   - 精确贴合实板左下角屏幕区渲染实时同步 0.96" IPS 迷你画面
import * as THREE from "./vendor/three.module.min.js";
import { GLTFLoader } from "./vendor/GLTFLoader.js";
import { OrbitControls } from "./vendor/OrbitControls.js";

class RealPcbViewer3D {
  constructor(canvas, tooltipEl, loadingEl, options = {}) {
    this.canvas = canvas;
    this.tooltipEl = tooltipEl;
    this.loadingEl = loadingEl;
    this.relayWeights = options.relayWeights || [];
    this.onToggleRelay = options.onToggleRelay || (() => {});

    this.ctrlWord = 0x0000;
    this.ohm = 500000;
    this.connected = false;
    this.active = true;
    this.rafId = null;

    // 1..15 继电器索引 -> { group, meshes, materials, origColors, badge, led, center, topY }
    this.relays = new Map();
    this.pickableMeshes = [];
    this.hoveredRelay = -1;
    // 继电器切换瞬态脉冲计时 (idx -> { until, turnedOn })
    this.relayPulses = new Map();

    // 实板同步迷你 0.96" OLED CanvasTexture
    this.oledCanvas = document.createElement("canvas");
    this.oledCanvas.width = 320;
    this.oledCanvas.height = 160;
    this.oledCtx = this.oledCanvas.getContext("2d");
    this.oledTex = new THREE.CanvasTexture(this.oledCanvas);
    this.oledTex.colorSpace = THREE.SRGBColorSpace;
    this.oledTex.anisotropy = 4;

    this.raycaster = new THREE.Raycaster();
    this.pointer = new THREE.Vector2(-2, -2);
    this.downPos = { x: 0, y: 0 };
    this.lastMouse = { x: 0, y: 0 };
    this.modelReady = false;
    this.boardSize = { x: 6.6, y: 1.5, z: 10.0 };

    // 相机平滑过渡目标
    this.camAnim = null;

    this._initScene();
    this._bindEvents();
    this._loadModel();
    this._startLoop();
  }

  _initScene() {
    this.scene = new THREE.Scene();

    this.renderer = new THREE.WebGLRenderer({
      canvas: this.canvas,
      antialias: true,
      alpha: true,
      powerPreference: "high-performance",
    });
    this.renderer.setPixelRatio(Math.min(window.devicePixelRatio || 1, 2));
    this.renderer.outputColorSpace = THREE.SRGBColorSpace;
    this.renderer.toneMapping = THREE.ACESFilmicToneMapping;
    this.renderer.toneMappingExposure = 1.05;

    // 离线程控摄影棚柔光箱环境贴图 (PMREM)，让金属焊盘/Type-C/芯片引脚/绿油阻焊呈现明亮高光反射而非死黑
    this.scene.environment = this._createStudioEnvMap();

    this.camera = new THREE.PerspectiveCamera(36, 16 / 9, 0.1, 200);
    this.camera.position.set(0.2, 11.2, 9.6);

    this.controls = new OrbitControls(this.camera, this.canvas);
    this.controls.enableDamping = true;
    this.controls.dampingFactor = 0.08;
    this.controls.minDistance = 4.5;
    this.controls.maxDistance = 30;
    this.controls.maxPolarAngle = Math.PI * 0.49;
    this.controls.target.set(0, 0.4, 0);
    this.controls.update();

    // 真实物理 PBR 棚拍布光：低环境底光保暗部对比，主光与轮廓光突出立体层次
    this.ambientLight = new THREE.AmbientLight(0xffffff, 0.14);
    this.scene.add(this.ambientLight);

    this.hemiLight = new THREE.HemisphereLight(0xf0f6fc, 0x161c22, 0.55);
    this.scene.add(this.hemiLight);

    this.keyLight = new THREE.DirectionalLight(0xffffff, 1.65);
    this.keyLight.position.set(7, 15, 11);
    this.scene.add(this.keyLight);

    this.leftSoftbox = new THREE.DirectionalLight(0xe4f1fb, 0.62);
    this.leftSoftbox.position.set(-11, 12, 7);
    this.scene.add(this.leftSoftbox);

    this.backKicker = new THREE.DirectionalLight(0xfff1de, 0.55);
    this.backKicker.position.set(10, 9, -9);
    this.scene.add(this.backKicker);

    this.overheadLamp = new THREE.PointLight(0xffffff, 1.2, 28, 1.5);
    this.overheadLamp.position.set(0, 7.6, 4.0);
    this.scene.add(this.overheadLamp);

    // 柔和工业工作台参考网格 (随深色/明亮主题切换颜色)
    this.grid = null;
    this._rebuildGrid("dark");

    this._resize();
  }

  _createStudioEnvMap() {
    const pmrem = new THREE.PMREMGenerator(this.renderer);
    pmrem.compileEquirectangularShader();

    const envScene = new THREE.Scene();
    envScene.background = new THREE.Color(0x161c23);

    // 顶部柔和灰白柔光箱（避免把平铺绿油 PCB 照得发白）
    const topPanel = new THREE.Mesh(
      new THREE.PlaneGeometry(16, 16),
      new THREE.MeshBasicMaterial({ color: 0x76828e, side: THREE.DoubleSide })
    );
    topPanel.position.set(0, 8, 0);
    topPanel.rotation.x = Math.PI / 2;
    envScene.add(topPanel);

    // 左侧冷灰柔光板
    const leftPanel = new THREE.Mesh(
      new THREE.PlaneGeometry(14, 9),
      new THREE.MeshBasicMaterial({ color: 0x627484, side: THREE.DoubleSide })
    );
    leftPanel.position.set(-9, 3, 2);
    leftPanel.rotation.y = Math.PI / 2;
    envScene.add(leftPanel);

    // 右侧暖灰柔光板
    const rightPanel = new THREE.Mesh(
      new THREE.PlaneGeometry(14, 9),
      new THREE.MeshBasicMaterial({ color: 0x756d63, side: THREE.DoubleSide })
    );
    rightPanel.position.set(9, 3, 2);
    rightPanel.rotation.y = -Math.PI / 2;
    envScene.add(rightPanel);

    // 前方低亮补光板
    const frontPanel = new THREE.Mesh(
      new THREE.PlaneGeometry(16, 8),
      new THREE.MeshBasicMaterial({ color: 0x5c6d67, side: THREE.DoubleSide })
    );
    frontPanel.position.set(0, 3.5, 10);
    envScene.add(frontPanel);

    const rt = pmrem.fromScene(envScene, 0.04);
    pmrem.dispose();
    return rt.texture;
  }

  _rebuildGrid(theme) {
    if (this.grid) {
      this.scene.remove(this.grid);
      this.grid.geometry.dispose();
      if (Array.isArray(this.grid.material)) this.grid.material.forEach((m) => m.dispose());
      else this.grid.material.dispose();
    }
    const isLight = theme === "light";
    const c1 = isLight ? 0x94b8aa : 0x2a4e42;
    const c2 = isLight ? 0xcad6e2 : 0x1d262f;
    this.grid = new THREE.GridHelper(22, 22, c1, c2);
    this.grid.position.y = -0.35;
    this.scene.add(this.grid);
  }

  setTheme(theme) {
    const isLight = theme === "light";
    this.renderer.toneMappingExposure = isLight ? 1.12 : 1.05;
    if (this.ambientLight) this.ambientLight.intensity = isLight ? 0.20 : 0.14;
    if (this.hemiLight) {
      this.hemiLight.groundColor.setHex(isLight ? 0x7e8f9f : 0x161c22);
      this.hemiLight.intensity = isLight ? 0.68 : 0.55;
    }
    this._rebuildGrid(theme);
  }

  _loadModel() {
    const loader = new GLTFLoader();
    loader.load(
      "./models/pcb.glb",
      (gltf) => {
        const root = gltf.scene;

        // 1. EasyEDA STEP 导出为米单位且 +Z 为元件面朝上：放大 100 倍 (1 单位 = 1 cm)，绕 X 轴旋转 -90° 使元件面朝 +Y
        const wrapper = new THREE.Group();
        root.rotation.x = -Math.PI / 2;
        root.scale.setScalar(100);
        wrapper.add(root);
        wrapper.updateMatrixWorld(true);

        // 2. 计算整体包围盒并将 PCB 居中到原点，底面落在 y = 0
        const rawBox = new THREE.Box3().setFromObject(wrapper);
        const center = new THREE.Vector3();
        rawBox.getCenter(center);
        wrapper.position.set(-center.x, -rawBox.min.y, -center.z);
        wrapper.updateMatrixWorld(true);

        const finalBox = new THREE.Box3().setFromObject(wrapper);
        const size = new THREE.Vector3();
        finalBox.getSize(size);
        this.boardSize = { x: size.x, y: size.y, z: size.z };
        this.boardBox = finalBox;

        // 3. 修正 glTF 2.0 缺省 metallicFactor=1.0 的问题：
        //    按真实物理属性区分非金属（绿油阻焊、丝印、黑塑封装、继电器外壳、陶瓷电容）与金属（沉金焊盘、焊锡引脚、Type-C 金属壳、EC11 金属轴）
        const METAL_MATS = new Set([
          "mat_0", "mat_3", "mat_6", "mat_10", "mat_13", "mat_14", "mat_16",
          "mat_17", "mat_18", "mat_19", "mat_20", "mat_22", "mat_24", "mat_25",
          "mat_27", "mat_28", "mat_29", "mat_30", "mat_33",
        ]);
        const DARK_PLASTIC_MATS = new Set([
          "mat_4", "mat_5", "mat_7", "mat_8", "mat_11", "mat_15", "mat_21", "mat_31",
        ]);
        const patchedMats = new Set();
        wrapper.traverse((obj) => {
          if (!obj.isMesh || !obj.material) return;
          const mats = Array.isArray(obj.material) ? obj.material : [obj.material];
          mats.forEach((m) => {
            if (patchedMats.has(m)) return;
            patchedMats.add(m);
            // STEP -> GLB 导出时直接写入了 sRGB 色值，需转为线性空间以还原真实色深与对比度
            if (m.color) m.color.convertSRGBToLinear();
            const nm = m.name || "";
            if (nm === "mat_1") {
              // PCB 绿油阻焊层：深邃饱满的半哑光环氧树脂（非金属）
              m.metalness = 0.05;
              m.roughness = 0.38;
              if ("envMapIntensity" in m) m.envMapIntensity = 0.42;
            } else if (nm === "mat_2") {
              // 白色丝印油墨：纯哑光非金属
              m.metalness = 0.0;
              m.roughness = 0.88;
              if ("envMapIntensity" in m) m.envMapIntensity = 0.15;
            } else if (nm === "mat_9") {
              // HRS1H 继电器金黄 PBT 塑料壳 (Three.js setHex 已自动按 sRGB->Linear 转换)
              m.metalness = 0.03;
              m.roughness = 0.44;
              if (m.color) m.color.setHex(0xebb224);
              if ("envMapIntensity" in m) m.envMapIntensity = 0.38;
            } else if (nm === "mat_12") {
              // MLCC 棕色陶瓷电容
              m.metalness = 0.06;
              m.roughness = 0.32;
              if ("envMapIntensity" in m) m.envMapIntensity = 0.45;
            } else if (DARK_PLASTIC_MATS.has(nm)) {
              // 芯片环氧黑塑 / 接线端子 / 按键帽 / 排线座：深沉哑光黑塑
              m.metalness = 0.06;
              m.roughness = 0.54;
              if (m.color && m.color.r < 0.015 && m.color.g < 0.015 && m.color.b < 0.015) {
                m.color.setHex(0x20252c);
              }
              if ("envMapIntensity" in m) m.envMapIntensity = 0.42;
            } else if (METAL_MATS.has(nm)) {
              // 沉金焊盘 / Type-C 钢壳 / 芯片引脚 / EC11 金属转轴：真实金属质感
              m.metalness = 0.85;
              m.roughness = 0.26;
              if ("envMapIntensity" in m) m.envMapIntensity = 1.05;
            } else {
              // 其余塑料壳体/灯珠透镜等非金属
              m.metalness = 0.05;
              m.roughness = 0.50;
              if ("envMapIntensity" in m) m.envMapIntensity = 0.38;
            }
            m.needsUpdate = true;
          });
        });

        this.scene.add(wrapper);
        this.pcbGroup = wrapper;

        // 4. 绑定真实 RLY1..RLY15 节点并生成顶部状态指示灯 + 编号徽章
        this._bindRelays(wrapper);

        // 5. 在实板左下角屏幕丝印区精确贴装实时同步 0.96" IPS 迷你屏
        this._attachLiveOled(wrapper, finalBox);

        this.modelReady = true;
        if (this.loadingEl) this.loadingEl.classList.add("hidden");

        this._applyRelayVisuals();
        this._redrawOled();
        this.setPreset("iso", true);
      },
      undefined,
      (err) => {
        console.error("Failed to load pcb.glb:", err);
        if (this.loadingEl) {
          this.loadingEl.textContent = "3D 模型加载失败，请检查 ui/models/pcb.glb";
        }
      }
    );
  }

  _makeBadgeTexture(idx, label, isOn) {
    const c = document.createElement("canvas");
    c.width = 160;
    c.height = 96;
    const ctx = c.getContext("2d");

    ctx.clearRect(0, 0, c.width, c.height);
    // 顶部半透明深色工业标签底
    ctx.fillStyle = isOn ? "rgba(14, 52, 37, 0.92)" : "rgba(22, 26, 32, 0.84)";
    ctx.strokeStyle = isOn ? "#3ee29b" : "#f59e0b";
    ctx.lineWidth = 5;
    ctx.beginPath();
    ctx.roundRect(6, 6, 148, 84, 14);
    ctx.fill();
    ctx.stroke();

    // 编号 K1..K15
    ctx.fillStyle = isOn ? "#3ee29b" : "#fbbf24";
    ctx.font = "700 38px Consolas, monospace";
    ctx.textAlign = "center";
    ctx.textBaseline = "middle";
    ctx.fillText(`K${idx}`, 80, 34);

    // 阻值
    ctx.fillStyle = "#eef2f6";
    ctx.font = "600 24px Consolas, monospace";
    ctx.fillText(label.replace(" ", ""), 80, 70);

    const tex = new THREE.CanvasTexture(c);
    tex.colorSpace = THREE.SRGBColorSpace;
    tex.anisotropy = 4;
    return tex;
  }

  _bindRelays(wrapper) {
    for (let idx = 1; idx <= 15; idx++) {
      const node = wrapper.getObjectByName(`RLY${idx}`);
      if (!node) continue;

      const meshes = [];
      const clonedMats = [];
      node.traverse((child) => {
        if (!child.isMesh) return;
        child.userData.relayIdx = idx;
        meshes.push(child);
        this.pickableMeshes.push(child);

        // 独立克隆材质，避免 15 颗继电器共享同一材质导致一起变色
        if (Array.isArray(child.material)) {
          child.material = child.material.map((m) => {
            const cm = m.clone();
            clonedMats.push({ mat: cm, origColor: cm.color.clone() });
            return cm;
          });
        } else if (child.material) {
          const cm = child.material.clone();
          child.material = cm;
          clonedMats.push({ mat: cm, origColor: cm.color.clone() });
        }
      });

      const box = new THREE.Box3().setFromObject(node);
      const c = new THREE.Vector3();
      const s = new THREE.Vector3();
      box.getCenter(c);
      box.getSize(s);

      // 在真实继电器顶面贴一片超薄丝印铭牌 + 发光 LED 条
      const info = this.relayWeights[idx - 1] || { idx, label: "" };
      const texOff = this._makeBadgeTexture(idx, info.label, false);
      const texOn = this._makeBadgeTexture(idx, info.label, true);

      const badgeW = Math.min(s.x, s.z) * 0.86;
      const badgeH = badgeW * 0.62;
      const badgeGeo = new THREE.PlaneGeometry(badgeW, badgeH);
      const badgeMat = new THREE.MeshBasicMaterial({
        map: texOff,
        transparent: true,
        depthWrite: false,
      });
      const badgeMesh = new THREE.Mesh(badgeGeo, badgeMat);
      badgeMesh.rotation.x = -Math.PI / 2;
      badgeMesh.position.set(c.x, box.max.y + 0.025, c.z);
      badgeMesh.userData.relayIdx = idx;
      this.scene.add(badgeMesh);
      this.pickableMeshes.push(badgeMesh);

      // 顶部状态发光条
      const ledGeo = new THREE.BoxGeometry(s.x * 0.62, 0.05, 0.14);
      const ledMat = new THREE.MeshStandardMaterial({
        color: 0x3b4552,
        emissive: 0x000000,
        emissiveIntensity: 1.4,
        roughness: 0.25,
      });
      const ledMesh = new THREE.Mesh(ledGeo, ledMat);
      ledMesh.position.set(c.x, box.max.y + 0.03, box.max.z - 0.22);
      ledMesh.userData.relayIdx = idx;
      this.scene.add(ledMesh);

      this.relays.set(idx, {
        idx,
        node,
        meshes,
        mats: clonedMats,
        badgeMesh,
        badgeMat,
        texOff,
        texOn,
        ledMat,
        info,
      });
    }
  }

  _attachLiveOled(wrapper, boardBox) {
    // 遍历寻找面积最大且厚度 < 0.35cm 的网格，即为真实 PCB 基板 (65.68mm × 99.97mm × 1.6mm)
    // 避免 GLTFLoader 清洗特殊符号导致按名查找失败，或误取整个板卡含 EC11 旋钮的 max.y
    let pcbBox = null;
    let bestArea = 0;
    const tmpBox = new THREE.Box3();
    const tmpSize = new THREE.Vector3();
    wrapper.traverse((obj) => {
      if (!obj.isMesh) return;
      tmpBox.setFromObject(obj);
      tmpBox.getSize(tmpSize);
      const area = tmpSize.x * tmpSize.z;
      if (tmpSize.y < 0.35 && area > bestArea) {
        bestArea = area;
        pcbBox = tmpBox.clone();
      }
    });

    if (!pcbBox) pcbBox = boardBox;
    const pcbTopY = pcbBox.max.y;

    const fpc = wrapper.getObjectByName("FPC1");
    let screenZ = pcbBox.max.z - 1.48;
    if (fpc) {
      const fBox = new THREE.Box3().setFromObject(fpc);
      screenZ = (fBox.min.z + fBox.max.z) * 0.5;
    }

    // 0.96" IPS 玻璃模组实际尺寸约 27.4mm × 13.2mm (Three.js 1 单位 = 1cm)
    // 实板左下角 SCREEN 白色丝印框：左边界距 PCB 左边约 1.8mm，右边界贴齐 FPC 排线开槽 (~29.2mm)
    const bezelW = 2.74;
    const bezelD = 1.32;
    const screenW = 2.40;
    const screenD = 1.14;
    const screenX = pcbBox.min.x + 1.56;

    // 黑色玻璃外壳底座 + 实时发光显示面（平贴在 PCB 顶面）
    const bezelGeo = new THREE.BoxGeometry(bezelW, 0.16, bezelD);
    const bezelMat = new THREE.MeshStandardMaterial({
      color: 0x0b0f13,
      roughness: 0.22,
      metalness: 0.35,
    });
    const bezel = new THREE.Mesh(bezelGeo, bezelMat);
    bezel.position.set(screenX, pcbTopY + 0.08, screenZ);
    this.scene.add(bezel);

    const screenGeo = new THREE.PlaneGeometry(screenW, screenD);
    const screenMat = new THREE.MeshBasicMaterial({ map: this.oledTex });
    const screenMesh = new THREE.Mesh(screenGeo, screenMat);
    screenMesh.rotation.x = -Math.PI / 2;
    screenMesh.position.set(screenX - 0.04, pcbTopY + 0.165, screenZ);
    this.scene.add(screenMesh);
  }

  _redrawOled() {
    const ctx = this.oledCtx;
    const w = 320, h = 160;
    ctx.fillStyle = "#121518";
    ctx.fillRect(0, 0, w, h);

    // 顶栏
    ctx.fillStyle = "#1b2026";
    ctx.fillRect(0, 0, w, 28);
    ctx.fillStyle = "#2dc482";
    ctx.fillRect(8, 6, 6, 16);
    ctx.fillStyle = "#eef2f6";
    ctx.font = '600 18px "Microsoft YaHei", sans-serif';
    ctx.textAlign = "left";
    ctx.textBaseline = "middle";
    ctx.fillText("程控电阻", 22, 15);

    ctx.fillStyle = "#133a29";
    ctx.strokeStyle = "#2dc482";
    ctx.lineWidth = 2;
    ctx.beginPath();
    ctx.roundRect(244, 4, 68, 20, 6);
    ctx.fill();
    ctx.stroke();
    ctx.fillStyle = "#3ee29b";
    ctx.font = "700 13px Consolas, monospace";
    ctx.textAlign = "center";
    ctx.fillText(this.connected ? "USB" : "RUN", 278, 15);

    // 主读数卡片
    ctx.fillStyle = "#1f242a";
    ctx.strokeStyle = "#2c333b";
    ctx.lineWidth = 2;
    ctx.beginPath();
    ctx.roundRect(8, 36, 304, 78, 10);
    ctx.fill();
    ctx.stroke();

    const kVal = (this.ohm / 1000).toFixed(1).padStart(5, "0");
    ctx.fillStyle = "#eef2f6";
    ctx.font = "700 46px Consolas, monospace";
    ctx.textAlign = "left";
    ctx.fillText(kVal, 24, 74);

    ctx.fillStyle = "#2dc482";
    ctx.font = "700 28px Consolas, sans-serif";
    ctx.fillText("kΩ", 172, 77);

    // 右侧吸合计数
    let onCnt = 0;
    for (let i = 0; i < 15; i++) if ((this.ctrlWord >> i) & 1) onCnt++;
    ctx.fillStyle = "#133a29";
    ctx.strokeStyle = "#256d4e";
    ctx.beginPath();
    ctx.roundRect(230, 56, 72, 34, 6);
    ctx.fill();
    ctx.stroke();
    ctx.fillStyle = "#3ee29b";
    ctx.font = "700 18px Consolas, monospace";
    ctx.textAlign = "center";
    ctx.fillText(`${String(onCnt).padStart(2, "0")}/15`, 266, 74);

    // 底部 15 路指示条
    for (let i = 0; i < 15; i++) {
      const on = ((this.ctrlWord >> i) & 1) === 1;
      ctx.fillStyle = on ? "#2dc482" : "#252b33";
      ctx.fillRect(12 + i * 20, 128, 15, 18);
    }

    this.oledTex.needsUpdate = true;
  }

  _applyRelayVisuals() {
    if (!this.modelReady) return;
    const emeraldTint = new THREE.Color(0x28b878);
    const emeraldEmissive = new THREE.Color(0x168052);
    const hoverEmissive = new THREE.Color(0x2f6b8a);
    const zeroEmissive = new THREE.Color(0x000000);

    for (const [idx, r] of this.relays.entries()) {
      const isOn = ((this.ctrlWord >> (idx - 1)) & 1) === 1;
      const isHover = this.hoveredRelay === idx;

      for (const item of r.mats) {
        if (isOn) {
          // 吸合旁路：在原有材质上混合工业翡翠绿并微微自发光
          item.mat.color.copy(item.origColor).lerp(emeraldTint, 0.72);
          if (item.mat.emissive) {
            item.mat.emissive.copy(emeraldEmissive);
            item.mat.emissiveIntensity = isHover ? 0.95 : 0.42;
          }
        } else {
          // 释放串入：还原真实 STEP 模型原本的金黄外壳色彩
          item.mat.color.copy(item.origColor);
          if (item.mat.emissive) {
            item.mat.emissive.copy(isHover ? hoverEmissive : zeroEmissive);
            item.mat.emissiveIntensity = isHover ? 0.55 : 0.0;
          }
        }
      }

      const targetTex = isOn ? r.texOn : r.texOff;
      if (r.badgeMat.map !== targetTex) {
        r.badgeMat.map = targetTex;
        r.badgeMat.needsUpdate = true;
      }

      if (isOn) {
        r.ledMat.color.setHex(0x3ee29b);
        r.ledMat.emissive.setHex(0x2dc482);
        r.ledMat.emissiveIntensity = 1.6;
      } else {
        r.ledMat.color.setHex(0x475569);
        r.ledMat.emissive.setHex(0x000000);
        r.ledMat.emissiveIntensity = 0;
      }
    }
  }

  setState({ ctrlWord, ohm, connected }) {
    let dirty = false;
    if (typeof ctrlWord === "number" && ctrlWord !== this.ctrlWord) {
      const changed = this.ctrlWord ^ ctrlWord;
      const now = performance.now();
      for (let bit = 0; bit < 15; bit++) {
        if ((changed >> bit) & 1) {
          this.relayPulses.set(bit + 1, {
            until: now + 320,
            turnedOn: ((ctrlWord >> bit) & 1) === 1,
          });
        }
      }
      this.ctrlWord = ctrlWord;
      dirty = true;
    }
    if (typeof ohm === "number" && ohm !== this.ohm) {
      this.ohm = ohm;
      dirty = true;
    }
    if (typeof connected === "boolean" && connected !== this.connected) {
      this.connected = connected;
      dirty = true;
    }
    if (dirty) {
      this._applyRelayVisuals();
      this._redrawOled();
    }
  }

  setPreset(name, instant = false) {
    const scale = Math.max(this.boardSize.x, this.boardSize.z);
    let pos, tgt;
    if (name === "top") {
      // 俯视：抬高机位完整露出全板，并保持 x=0、pos.z > tgt.z，彻底消除极点翻转与偏角
      pos = new THREE.Vector3(0, scale * 1.92, 0.35);
      tgt = new THREE.Vector3(0, 0.25, 0.0);
    } else if (name === "front") {
      pos = new THREE.Vector3(0, scale * 0.72, scale * 1.42);
      tgt = new THREE.Vector3(0, 0.35, 0.25);
    } else {
      // 默认等轴测：全板居中留白，完整露出 15 颗继电器 + 左下实时屏幕 + EC11 + 双 Type-C
      pos = new THREE.Vector3(-scale * 0.56, scale * 1.24, scale * 1.10);
      tgt = new THREE.Vector3(0.05, 0.35, 0.35);
    }

    if (instant) {
      this.camera.position.copy(pos);
      this.controls.target.copy(tgt);
      this.camera.up.set(0, 1, 0);
      this.controls.update();
      this.camAnim = null;
    } else {
      this.camAnim = {
        startPos: this.camera.position.clone(),
        startTgt: this.controls.target.clone(),
        endPos: pos,
        endTgt: tgt,
        startTime: performance.now(),
        duration: 420,
      };
    }
  }

  setActive(flag) {
    this.active = Boolean(flag);
    if (this.active) {
      this._resize();
      this._applyRelayVisuals();
      this._redrawOled();
      this._startLoop();
    } else if (this.rafId) {
      cancelAnimationFrame(this.rafId);
      this.rafId = null;
    }
  }

  _resize() {
    const rect = this.canvas.getBoundingClientRect();
    if (rect.width < 10 || rect.height < 10) return;
    this.renderer.setSize(rect.width, rect.height, false);
    this.camera.aspect = rect.width / rect.height;
    this.camera.updateProjectionMatrix();
  }

  _pickRelayAt(clientX, clientY) {
    if (!this.modelReady || !this.pickableMeshes.length) return -1;
    const rect = this.canvas.getBoundingClientRect();
    this.pointer.x = ((clientX - rect.left) / rect.width) * 2 - 1;
    this.pointer.y = -((clientY - rect.top) / rect.height) * 2 + 1;
    this.raycaster.setFromCamera(this.pointer, this.camera);
    const hits = this.raycaster.intersectObjects(this.pickableMeshes, false);
    for (const h of hits) {
      const idx = h.object.userData?.relayIdx;
      if (idx) return idx;
    }
    return -1;
  }

  _bindEvents() {
    const ro = new ResizeObserver(() => this._resize());
    ro.observe(this.canvas);

    this.canvas.addEventListener("pointerdown", (e) => {
      this.camAnim = null;
      this.downPos = { x: e.clientX, y: e.clientY };
    });

    this.canvas.addEventListener("pointermove", (e) => {
      const rect = this.canvas.getBoundingClientRect();
      this.lastMouse = { x: e.clientX - rect.left, y: e.clientY - rect.top };
      if (e.buttons !== 0) {
        if (this.tooltipEl) this.tooltipEl.classList.remove("show");
        return;
      }
      const hit = this._pickRelayAt(e.clientX, e.clientY);
      if (hit !== this.hoveredRelay) {
        this.hoveredRelay = hit;
        this._applyRelayVisuals();
      }
      this.canvas.style.cursor = hit > 0 ? "pointer" : "grab";
      if (hit > 0 && this.tooltipEl) {
        const r = this.relays.get(hit);
        const isOn = ((this.ctrlWord >> (hit - 1)) & 1) === 1;
        this.tooltipEl.innerHTML = `
          <strong>RLY${String(hit).padStart(2, "0")}</strong>
          <span class="tt-ohm">${r.info.label}</span>
          <span class="tt-state ${isOn ? "on" : "off"}">${isOn ? "旁路 ON" : "串入 OFF"}</span>
          <small>点击切换</small>
        `;
        const left = Math.min(rect.width - 180, Math.max(8, this.lastMouse.x + 14));
        const top = Math.max(8, this.lastMouse.y - 38);
        this.tooltipEl.style.left = `${left}px`;
        this.tooltipEl.style.top = `${top}px`;
        this.tooltipEl.classList.add("show");
      } else if (this.tooltipEl) {
        this.tooltipEl.classList.remove("show");
      }
    });

    this.canvas.addEventListener("pointerup", (e) => {
      if (e.button !== 0) return;
      const moved = Math.hypot(e.clientX - this.downPos.x, e.clientY - this.downPos.y);
      if (moved < 5) {
        const hit = this._pickRelayAt(e.clientX, e.clientY);
        if (hit > 0) {
          const curOn = ((this.ctrlWord >> (hit - 1)) & 1) === 1;
          this.onToggleRelay(hit, curOn ? 0 : 1);
        }
      }
    });

    this.canvas.addEventListener("pointerleave", () => {
      if (this.hoveredRelay !== -1) {
        this.hoveredRelay = -1;
        this._applyRelayVisuals();
      }
      if (this.tooltipEl) this.tooltipEl.classList.remove("show");
    });
  }

  _startLoop() {
    if (this.rafId) return;
    const renderFrame = () => {
      if (!this.active) {
        this.rafId = null;
        return;
      }
      if (this.camAnim) {
        const a = this.camAnim;
        const rawT = Math.min(1, (performance.now() - a.startTime) / a.duration);
        const ease = 1 - Math.pow(1 - rawT, 3); // easeOutCubic
        this.camera.position.lerpVectors(a.startPos, a.endPos, ease);
        this.controls.target.lerpVectors(a.startTgt, a.endTgt, ease);
        this.camera.up.set(0, 1, 0);
        // 动画期间关闭阻尼避免残余旋转惯性导致终态偏角，结束时精确落位
        this.controls.enableDamping = false;
        this.controls.update();
        if (rawT >= 1) {
          this.camera.position.copy(a.endPos);
          this.controls.target.copy(a.endTgt);
          this.controls.update();
          this.controls.enableDamping = true;
          this.camAnim = null;
        }
      } else {
        this.controls.enableDamping = true;
        this.controls.update();
      }
      if (this.relayPulses.size > 0 && this.modelReady) {
        const now = performance.now();
        for (const [idx, p] of this.relayPulses.entries()) {
          const r = this.relays.get(idx);
          if (!r) {
            this.relayPulses.delete(idx);
            continue;
          }
          const remain = p.until - now;
          if (remain <= 0) {
            this.relayPulses.delete(idx);
            const isOn = ((this.ctrlWord >> (idx - 1)) & 1) === 1;
            if (isOn) {
              r.ledMat.color.setHex(0x3ee29b);
              r.ledMat.emissive.setHex(0x2dc482);
              r.ledMat.emissiveIntensity = 1.6;
            } else {
              r.ledMat.color.setHex(0x475569);
              r.ledMat.emissive.setHex(0x000000);
              r.ledMat.emissiveIntensity = 0;
            }
          } else {
            const k = remain / 320; // 1 -> 0 平滑衰减
            if (p.turnedOn) {
              r.ledMat.color.setHex(0xb7ffde);
              r.ledMat.emissive.setHex(0x5ef7b5);
              r.ledMat.emissiveIntensity = 1.6 + k * 2.4;
            } else {
              r.ledMat.color.setHex(0xfbbf24);
              r.ledMat.emissive.setHex(0xf59e0b);
              r.ledMat.emissiveIntensity = k * 2.0;
            }
          }
        }
      }
      this.renderer.render(this.scene, this.camera);
      this.rafId = requestAnimationFrame(renderFrame);
    };
    this.rafId = requestAnimationFrame(renderFrame);
  }
}

window.RealPcbViewer3D = RealPcbViewer3D;
window.dispatchEvent(new CustomEvent("pcb3d-ready"));
