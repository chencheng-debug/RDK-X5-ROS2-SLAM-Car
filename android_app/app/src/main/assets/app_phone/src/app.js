import { call, initBridge, switchTransport, onData, onDisconnect, onLog, onDevices } from './bridge.js';
import { applyHandleTransform, computeStick, resetHandle } from './wheel.js';

const SEND_INTERVAL_MS = 50; // 20Hz
/** 前端版本号：日志第一行会打出来，用来判断"我看到的报错是不是旧代码"。 */
const UI_VERSION = '2026-12-22.2';
const SEQ_MOD = 10000; // 协议 v2：seq 4 位十进制，9999 回绕

/**
 * 定宽有符号整数：正数带 +，不足补零。
 * encodeSigned(-50, 3) → '-050'，encodeSigned(30, 3) → '+030'
 */
function encodeSigned(value, digits, maxAbs = 10 ** digits - 1) {
  // 宽度和取值范围是两回事：v 只允许 ±100、ω 只允许 ±300，
  // 但字段宽度是 3 位（能表示 999）。必须按协议范围钳位，不能只按位数。
  const limit = Math.min(maxAbs, 10 ** digits - 1);
  const clamped = Math.max(-limit, Math.min(limit, Math.round(Number(value) || 0)));
  return (clamped < 0 ? '-' : '+') + String(Math.abs(clamped)).padStart(digits, '0');
}

/** 协议 v2 校验和：* 之前全部字符的 ASCII 累加，取低 8 位，两位大写十六进制。 */
function checksumOf(body) {
  let sum = 0;
  for (let i = 0; i < body.length; i += 1) {
    sum += body.charCodeAt(i);
  }
  return (sum & 0xff).toString(16).toUpperCase().padStart(2, '0');
}

/**
 * 逐字符取低字节展开 hex，用于定位坏字节。
 * 专门配合原生侧「非法 UTF-8 退回 ISO-8859-1」的解码：
 * 那里每个字符就代表一个真实字节，charCodeAt 直接就是它。
 *
 * 必须用 for 按 UTF-16 码元遍历，**不能用 Array.from**：
 * Array.from 会按码点拆分，遇到代理对（U+10000 以上）只给一个元素，
 * 于是 hex 比 line.length 少字节——看着字节没问题、校验却不过，最误导人。
 * checksumOf 也是按码元累加的，这里必须和它对齐。
 */
function toByteHex(text) {
  const out = [];
  for (let i = 0; i < text.length; i += 1) {
    out.push((text.charCodeAt(i) & 0xff).toString(16).toUpperCase().padStart(2, '0'));
  }
  return out.join(' ');
}

/** 组装一帧：HEAD[,field...]*CS，不带结尾换行（sendLine 统一下发时补）。 */
function encodeFrame(head, fields = []) {
  const body = fields.length ? `${head},${fields.join(',')}` : head;
  return `${body}*${checksumOf(body)}`;
}

function seqField() {
  return String(state.seq).padStart(4, '0');
}
const HEARTBEAT_INTERVAL_MS = 1000;
/** 静止时 V 帧的发送间隔。必须小于车端看门狗 300ms，留 100ms 余量。 */
const IDLE_MOTION_INTERVAL_MS = 200;
const STATE_FRAME_TIMEOUT_MS = 3000;
const MAP_SAVE_TIMEOUT_MS = 8000;

/** T 帧状态位（bit3..7 保留，车端必须填 0）。 */
const FLAG_REMOTE = 0x1;
const FLAG_FAILSAFE = 0x2;
const FLAG_IMU = 0x4;

/** 建图模式文案，与 renderSlamState 的分支保持一致，供日志使用。 */
const SLAM_LABELS = ['空闲', '建图中', '已暂停', '已保存'];

const state = {
  tab: 'drivePage',
  connMode: 'spp',
  connected: false,
  device: null,
  devices: [],

  v: 0,
  w: 0,
  seq: 0,
  limitV: 0.5,
  limitW: 1.5,

  telemetry: { v: 0, w: 0, batt: null, slam: 0, pts: 0, flags: 0 },
  prevFlags: 0,
  telemetrySilent: false,
  telemetryEverSeen: false,
  slamElapsedStart: null,
  slamElapsedFrozen: null,

  logHex: false,
  logLines: [],
};

const el = {};
let sendTimer = null;
let heartbeatTimer = null;
let timeoutTimer = null;
let lastTelemetryAt = 0;
let stickActive = false;
let pendingRequestId = 0;
/** 上行行重组缓冲：原生推的是整行，网页串口推的是任意切片。 */
let rxBuffer = '';
/** 换行符丢失导致的「主动重同步」次数。 */
let resyncs = 0;

// ---- 原始接收记录（rawPage）----
/** 上限：2000 行 ≈ 3 分钟 @10Hz。够抓一次故障现场，重建 textarea 也不会卡。 */
const RAW_MAX_LINES = 2000;
/** 字符数上限 512KB：防止超长垃圾行把内存吃满。 */
const RAW_MAX_CHARS = 512 * 1024;
/** [{ at, text }]，text 是切出来的原始行（含坏字节，按字节映射成的字符）。 */
let rawEntries = [];
/** 当前累计字符数，配合 RAW_MAX_CHARS 做淘汰。 */
let rawChars = 0;
let rawPaused = false;
let rawDirty = false;
/** 上次渲染用的「时间戳模式」，切换时强制全量重建。 */
let rawBuiltWithStamp = null;
/** 状态帧连续校验失败计数：用于去重日志，只在关键次数打完整字节。 */
let frameFailures = 0;
/** 协议流里出现非 ASCII 的次数。污染往往是 10Hz 持续性的，必须限流。 */
let pollutedFrames = 0;
/** 帧尾多出 1~2 字节的次数（校验通过、数据可用，只做链路质量参考）。 */
let tailExtra = 0;
/** T 帧字段数/类型不对的次数。 */
let tFormatBad = 0;
/** T 帧数值超出协议范围（v ±100、w ±300）的次数。 */
let tRangeBad = 0;
/** S 帧字段数/类型/范围不对的次数。校验和通过、但用不了的帧。 */
let sFormatBad = 0;
/**
 * 「端口还开着但持续零字节」的提示只打一次。
 * 这种状态说明是对端停止发送，不是本地读取失败——Windows 的蓝牙虚拟串口
 * 在远端断开时不会报错，read() 只是永远等不到数据，只能靠这个组合区分。
 */
let longSilenceNoted = false;
/** 上一次把 T 帧打进日志的时间，用来把 10Hz 降到 2Hz 显示。 */
let lastMotionLogAt = 0;
/** 上一次发「静止 V 帧」的时间，静止时把 20Hz 降到 5Hz。 */
let lastIdleMotionAt = 0;

/**
 * 链路质量计数，5 秒一个窗口。
 * 做「电机转 / 不转」这类对比实验时，靠这行数字判断，不要靠眼睛数日志。
 */
const linkStats = { good: 0, bad: 0, tail: 0 };
let linkStatsAt = 0;

// =============================================================================
// 初始化
// =============================================================================
function cacheDom() {
  const ids = [
    'globalStatusDot',
    'headerLabelText',
    'txLed',
    'rxLed',
    'wheel',
    'wheelKnob',
    'readoutV',
    'readoutW',
    'readoutBatt',
    'readoutPts',
    'actualV',
    'actualW',
    'limitVInput',
    'limitVLabel',
    'limitWInput',
    'limitWLabel',
    'stopButton',
    'slamStateBadge',
    'slamHintText',
    'slamPoints',
    'slamElapsed',
    'slamMapName',
    'slamStartButton',
    'slamPauseButton',
    'slamStopButton',
    'mapNameInput',
    'slamSaveButton',
    'scanButton',
    'deviceList',
    'connectButton',
    'disconnectButton',
    'supportBadge',
    'logOutput',
    'logModeText',
    'logModeHex',
    'logClearButton',
    'rawCount',
    'rawCopyButton',
    'rawClearButton',
    'rawPauseButton',
    'rawTimestamp',
    'rawHexMark',
    'rawOutput',
    'rawTip',
    'toastLayer',
  ];
  for (const id of ids) {
    el[id] = document.getElementById(id);
  }
}

/** 当前底层通道：native / proxy / serial / ble / mock。切换模式时用它判断要不要介入。 */
let bridgeKind = 'mock';
/** 本机串口代理是否可用（由预览服务器提供，能列出带名字的 COM 口）。 */
let proxyAvailable = false;
// 本机串口代理的「附近蓝牙」扫描是否仍在进行（设备会边扫边追加到列表）
let nearbyScanning = false;

/** 依据当前通道更新徽章与提示。init 和「切换模式」共用，避免两处文案走偏。 */
function applyBridgeMeta(meta) {
  if (!meta) {
    return;
  }
  bridgeKind = meta.kind;
  if (meta.kind === 'proxy') {
    proxyAvailable = true;
  }
  const badge = el.supportBadge;
  badge.classList.remove('status-connected');
  badge.textContent =
    meta.kind === 'proxy' ? '本机串口'
      : meta.kind === 'serial' ? '网页串口'
        : meta.kind === 'ble' ? '网页蓝牙'
          : meta.native ? '原生桥接' : '浏览器模拟';

  if (meta.proxyUnsupported) {
    badge.textContent = '代理不可用';
    log('err', '没连上本机串口代理：请用 start-preview.bat 启动预览服务，并确认地址是 http://localhost:4174');
    return;
  }
  if (meta.serialUnsupported) {
    badge.textContent = '串口不可用';
    log('err', '这个浏览器没有 Web Serial：请用 Chrome 或 Edge，并通过 http://localhost:端口 打开（不要用 IP）');
    log('err', '若在手机上打开网页，浏览器不支持串口——请改用 APK');
    return;
  }
  if (meta.bluetoothUnsupported) {
    badge.textContent = '蓝牙不可用';
    log('err', '这个浏览器没有 Web Bluetooth：请用 Chrome/Edge，并通过 localhost 或 https 打开（手机访问 http://IP 不算安全上下文）');
    return;
  }

  if (meta.kind === 'proxy') {
    badge.classList.add('status-connected');
    log('sys', '本机串口代理：点「扫描 / 刷新」会列出带设备名的串口（如 HC-04 → COM14），点一下就能连，不用再在弹框里猜 COM 号');
    return;
  }

  if (meta.kind === 'serial') {
    badge.classList.add('status-connected');
    // 这里故意不写死 COM 号：换一个蓝牙模块，Windows 就会分配新的虚拟串口，
    // 写死会直接误导。浏览器也拿不到端口号（蓝牙串口无 VID/PID，getInfo 全是空）。
    log('sys', '串口模式：点「扫描 / 刷新」→ 在弹框里选你那个模块的串口。蓝牙串口在浏览器里都叫「蓝牙链接上的标准串行」、没有名字，选错口的表现是「打开成功但一直没有数据」');
    navigator.serial.getPorts()
      .then((granted) => {
        log('sys', granted.length
          ? `已授权 ${granted.length} 个串口，可直接连接`
          : '还没有授权过串口，点「扫描」时需要在弹框里选一个');
      })
      .catch((error) => {
        log('sys', `读取已授权串口失败：${error?.message ?? error}`);
      });
    return;
  }

  if (meta.kind === 'ble') {
    badge.classList.add('status-connected');
    log('sys', 'BLE 模式：点「扫描 / 刷新」→ 浏览器会列出附近的 BLE 设备名，点你的模块即可。经典蓝牙（HC-04）不会出现在这个列表里');
    return;
  }

  badge.classList.add('status-connected');
  log('sys', '当前是模拟数据（仅供 UI 调试）：扫描会列出 HC-04/HC-05/ESP32 三个假设备');
}

/**
 * 浏览器端：连接页的两个模式按钮直接切换底层通道。
 * 经典 SPP → Windows 虚拟 COM 口；BLE → Web Bluetooth（能扫出设备名、点一下连接）。
 * 安卓端两条模式都由原生处理，这里不介入。
 */
async function switchChannelForMode(mode) {
  if (document.documentElement.classList.contains('is-android-app')) {
    return;
  }
  // 纯 UI 演示（?transport=mock）时不要偷偷换成真蓝牙，否则点一下 BLE 就弹系统选择框
  if (bridgeKind === 'mock') {
    log('sys', '当前是模拟模式，不切换底层通道（想连真设备请用默认地址打开）');
    return;
  }
  if (state.connected) {
    try {
      await call('disconnect', { mode: state.connMode });
    } catch {
      /* 已断开 */
    }
    handleDisconnected('切换通道，已断开');
  }
  // 经典 SPP 优先走本机代理（能列出设备名）；没有代理再退回 Web Serial
  const kind = mode === 'ble' ? 'ble' : proxyAvailable ? 'proxy' : 'serial';
  const meta = switchTransport(kind);
  if (!meta) {
    return;
  }
  state.devices = [];
  state.device = null;
  renderDeviceList();
  renderConnectionState();
  applyBridgeMeta(meta);
}

async function init() {
  cacheDom();

  // initBridge 需要探测本机串口代理（一次本地 fetch），所以是异步的
  const bridge = await initBridge();
  log('sys', `前端版本 ${UI_VERSION}`);
  // 把「为什么连不上」需要的信息一次性打进日志。
  // 这几个值决定两条通道能不能用：非安全上下文、非 Chrome、手机浏览器，
  // 任一不满足都会让「扫描」拿不到任何设备，而界面上的表现完全一样。
  log('sys', `运行环境：${location.host || 'file://'} · 安全上下文 ${window.isSecureContext ? '是' : '否'} · Web Serial ${'serial' in navigator ? '可用' : '不可用'} · Web Bluetooth ${'bluetooth' in navigator ? '可用' : '不可用'}`);
  applyBridgeMeta(bridge);
  // URL 指定了 BLE 时把模式按钮也对齐，否则界面写「经典 SPP」实际却在走蓝牙
  if (bridge.kind === 'ble') {
    state.connMode = 'ble';
    document.querySelectorAll('.conn-tab[data-conn-mode]').forEach((t) => {
      t.classList.toggle('active', t.dataset.connMode === 'ble');
    });
  }

  bindNavigation();
  bindConnectionPage();
  bindDrivePage();
  bindSlamPage();
  bindRawPage();

  onData(handleIncoming);
  onDisconnect((reason) => {
    log('err', `链路断开：${reason}`);
    handleDisconnected(reason);
  });
  onLog((level, text) => {
    // 原生链路事件（MTU / profile / 失败详情），是排查真机问题的唯一线索
    if (text) {
      log(level === 'err' ? 'err' : 'sys', text);
    }
  });
  onDevices((info) => {
    if (!info || !Array.isArray(info.devices)) {
      return;
    }
    nearbyScanning = Boolean(info.scanning);
    if (state.connMode === 'ble') {
      return;
    }
    // 附近扫描结果只属于当前连接模式，别的通道（BLE/模拟）返回时忽略
    state.devices = info.devices;
    // 当前选中的设备若已不在列表里（比如被过滤），取消选中避免误导
    if (state.device && !state.devices.some((d) => d.address === state.device.address)) {
      state.device = null;
    }
    renderDeviceList();
    renderConnectionState();
    if (!el.scanButton.disabled) {
      el.scanButton.textContent = nearbyScanning ? '附近扫描中…' : '扫描 / 刷新';
    }
  });

  setupJoystick();

  // 浏览器预览时可用 ?tab=slamPage 直达某一页
  const params = new URLSearchParams(location.search);
  const initialTab = params.get('tab');
  if (initialTab && document.getElementById(initialTab)) {
    switchTab(initialTab);
  }

  // ?connected=1 让预览直接进入已连接状态，便于查看遥测与建图 UI
  if (params.get('connected') === '1' && !bridge.native) {
    state.device = { name: 'HC-04', address: '00:1A:7D:DA:71:04', bonded: true };
    call('connect', { mode: 'spp', device: state.device })
      .then(() => {
        state.connected = true;
        setStatus('connected', '已连接 HC-04');
        startStreaming();
        renderConnectionState();
        renderSlamState();
      })
      .catch(() => {});
  }

  renderConnectionState();
  renderTelemetry();
  renderSlamState();
}

// =============================================================================
// 导航
// =============================================================================
function bindNavigation() {
  document.querySelectorAll('.nav-item').forEach((btn) => {
    btn.addEventListener('click', () => {
      const target = btn.dataset.tabTarget;
      if (!target || target === state.tab) {
        return;
      }
      switchTab(target);
    });
  });
}

function switchTab(target) {
  // 离开驾驶页必须停车
  if (state.tab === 'drivePage' && target !== 'drivePage') {
    stopMotion('切换页面');
  }

  state.tab = target;

  document.querySelectorAll('.nav-item').forEach((btn) => {
    btn.classList.toggle('active', btn.dataset.tabTarget === target);
  });

  document.querySelectorAll('.app-page').forEach((page) => {
    page.classList.toggle('active', page.id === target);
  });

  // 原始记录页刚显示出来时，把后台攒下的内容一次性补上
  if (target === 'rawPage') {
    rawRender();
  }
}

// =============================================================================
// 摇杆
// =============================================================================
function setupJoystick() {
  const ring = el.wheel;
  const knob = el.wheelKnob;
  let pointerId = null;

  const radius = () => ring.clientWidth / 2;

  const updateFromEvent = (event) => {
    const rect = ring.getBoundingClientRect();
    const centerX = rect.left + rect.width / 2;
    const centerY = rect.top + rect.height / 2;
    const offsetX = event.clientX - centerX;
    const offsetY = event.clientY - centerY;

    const stick = computeStick(offsetX, offsetY, radius());
    applyHandleTransform(knob, stick.handleX, stick.handleY);

    const hasCommand = stick.v !== 0 || stick.w !== 0;
    if (hasCommand !== stickActive) {
      stickActive = hasCommand;
      ring.classList.toggle('is-dragging', stickActive);
    }

    state.v = stick.v * state.limitV;
    state.w = stick.w * state.limitW;
    renderReadouts();
  };

  const release = () => {
    if (pointerId === null) {
      return;
    }
    pointerId = null;
    stickActive = false;
    ring.classList.remove('is-dragging');
    resetHandle(knob);
    state.v = 0;
    state.w = 0;
    renderReadouts();
    // 松手立即停车，不等下一个 tick
    sendStopFrame('松手');
  };

  ring.addEventListener('pointerdown', (event) => {
    if (!state.connected) {
      toast('未连接，无法控制', 'err');
      return;
    }
    pointerId = event.pointerId;
    ring.setPointerCapture(event.pointerId);
    updateFromEvent(event);
  });

  ring.addEventListener('pointermove', (event) => {
    if (pointerId !== event.pointerId) {
      return;
    }
    updateFromEvent(event);
  });

  ring.addEventListener('pointerup', release);
  ring.addEventListener('pointercancel', release);
  ring.addEventListener('lostpointercapture', release);

  window.addEventListener('blur', () => {
    release();
    stopMotion('窗口失焦');
  });

  document.addEventListener('visibilitychange', () => {
    if (document.hidden) {
      release();
      stopMotion('App 退到后台');
    }
  });
}

// =============================================================================
// 驾驶页
// =============================================================================
function bindDrivePage() {
  el.limitVInput.addEventListener('input', () => {
    state.limitV = Number(el.limitVInput.value) / 100;
    el.limitVLabel.textContent = `${state.limitV.toFixed(2)} m/s`;
  });

  el.limitWInput.addEventListener('input', () => {
    state.limitW = Number(el.limitWInput.value) / 100;
    el.limitWLabel.textContent = `${state.limitW.toFixed(2)} rad/s`;
  });

  el.stopButton.addEventListener('click', () => {
    resetHandle(el.wheelKnob);
    stickActive = false;
    el.wheel.classList.remove('is-dragging');
    state.v = 0;
    state.w = 0;
    renderReadouts();
    stopMotion('急停按钮');
  });
}

function renderReadouts() {
  // 摇杆目标值（不是车端回传值），即时响应手指
  el.readoutV.textContent = state.v.toFixed(2);
  el.readoutW.textContent = state.w.toFixed(2);
}

// =============================================================================
// 建图页
// =============================================================================
function bindSlamPage() {
  el.slamStartButton.addEventListener('click', () => issueSlam('start'));
  el.slamPauseButton.addEventListener('click', () =>
    issueSlam(state.telemetry.slam === 2 ? 'resume' : 'pause'),
  );
  el.slamStopButton.addEventListener('click', () => issueSlam('stop'));
  el.slamSaveButton.addEventListener('click', () =>
    issueSlam('save', el.mapNameInput.value.trim() || 'map'),
  );
}

// STM32 的 ack 只表示已转发。等 X5 的状态事件或 S 帧确认后再提示成功。
const SLAM_FEEDBACK = {
  start: { sent: '开始建图指令已发送', done: '已经开始建图', mode: 1 },
  resume: { sent: '继续建图指令已发送', done: '已继续建图', mode: 1 },
  pause: { sent: '暂停建图指令已发送', done: '已暂停建图', mode: 2 },
  stop: { sent: '停止建图指令已发送', done: '已停止建图', mode: 0 },
  save: { sent: '保存地图指令已发送', done: '地图已保存', mode: 3 },
};

let slamPending = null;

function clearSlamPending() {
  if (slamPending) {
    clearTimeout(slamPending.timer);
    slamPending = null;
  }
}

function matchSlamFeedback(mode) {
  if (slamPending?.fb.mode !== mode) {
    return;
  }
  const text = slamPending.fb.done;
  clearSlamPending();
  log('sys', text);
  toast(text, 'ok');
}

async function issueSlam(cmd, name) {
  if (!state.connected) {
    toast('未连接', 'err');
    return;
  }
  // 开始和继续都要求进入模式 1，暂停中的 X5 会复用当前建图进程。
  const payload = { cmd: cmd === 'resume' ? 'start' : cmd };
  if (name) {
    payload.name = name;
  }

  const fb = SLAM_FEEDBACK[cmd];
  clearSlamPending();
  const pending = { fb };
  slamPending = pending;
  pending.timer = setTimeout(() => {
    if (slamPending !== pending) {
      return;
    }
    clearSlamPending();
    log('err', `建图命令 ${cmd} 未收到 X5 状态确认`);
    toast('未收到 X5 状态确认，请检查建图状态', 'err');
  }, 30000);

  log('sys', `${fb.sent}，等待车端确认…`);
  toast(fb.sent, 'ok');
  try {
    await call('slam', payload);
    if (slamPending === pending) {
      log('sys', '指令已转发，等待 X5 状态确认');
    }
  } catch (error) {
    // 状态帧可能先于回执到达，旧请求也不能清除后续命令。
    if (slamPending !== pending) {
      return;
    }
    if (/超时/.test(error.message || '')) {
      log('sys', '转发回执超时，继续等待 X5 状态确认');
      return;
    }
    clearSlamPending();
    log('err', `建图命令 ${cmd} 未确认：${error.message}`);
    toast(`指令未确认：${error.message}`, 'err');
  }
}

function renderSlamState() {
  const slam = state.telemetry.slam;
  const active = state.connected;

  const badge = el.slamStateBadge;
  badge.classList.remove('running', 'paused', 'saved');

  switch (slam) {
    case 1:
      badge.textContent = '建图中';
      badge.classList.add('running');
      el.slamHintText.textContent = '正在采集地图';
      break;
    case 2:
      badge.textContent = '已暂停';
      badge.classList.add('paused');
      el.slamHintText.textContent = '已暂停，可继续';
      break;
    case 3:
      badge.textContent = '已保存';
      badge.classList.add('saved');
      el.slamHintText.textContent = '地图已保存';
      break;
    default:
      badge.textContent = '空闲';
      el.slamHintText.textContent = '未开始建图';
      break;
  }

  el.slamStartButton.disabled = !active || slam === 1 || slam === 2;
  el.slamPauseButton.disabled = !active || slam === 0 || slam === 3;
  el.slamPauseButton.textContent = slam === 2 ? '继续' : '暂停';
  el.slamStopButton.disabled = !active || slam === 0;
  el.slamSaveButton.disabled = !active;

  el.slamPoints.textContent = String(state.telemetry.pts ?? 0);
  el.slamMapName.textContent = el.mapNameInput.value.trim() || '--';
  renderElapsed();
}

function renderElapsed() {
  let elapsedMs = 0;
  if (state.telemetry.slam === 1 && state.slamElapsedStart) {
    elapsedMs = Date.now() - state.slamElapsedStart;
  } else if (state.slamElapsedStart && state.slamElapsedFrozen) {
    elapsedMs = state.slamElapsedFrozen - state.slamElapsedStart;
  }
  const seconds = Math.max(0, Math.floor(elapsedMs / 1000));
  const mm = String(Math.floor(seconds / 60)).padStart(2, '0');
  const ss = String(seconds % 60).padStart(2, '0');
  el.slamElapsed.textContent = `${mm}:${ss}`;
}

// =============================================================================
// 连接页
// =============================================================================
function bindConnectionPage() {
  document.querySelectorAll('.conn-tab[data-conn-mode]').forEach((tab) => {
    tab.addEventListener('click', () => {
      const next = tab.dataset.connMode;
      if (next === state.connMode) {
        return;
      }
      state.connMode = next;
      document.querySelectorAll('.conn-tab[data-conn-mode]').forEach((t) => {
        t.classList.toggle('active', t === tab);
      });
      // 浏览器端：模式按钮同时切换底层通道（SPP→串口，BLE→Web Bluetooth）
      switchChannelForMode(next);
    });
  });

  el.scanButton.addEventListener('click', scanDevices);
  el.connectButton.addEventListener('click', () => connectDevice());
  el.disconnectButton.addEventListener('click', disconnectDevice);

  el.logModeText.addEventListener('click', () => setLogMode(false));
  el.logModeHex.addEventListener('click', () => setLogMode(true));
  el.logClearButton.addEventListener('click', () => {
    state.logLines = [];
    el.logOutput.innerHTML = '';
  });

  el.mapNameInput.addEventListener('input', renderSlamState);
}

async function scanDevices() {
  el.scanButton.disabled = true;
  el.scanButton.textContent = '扫描中…';
  nearbyScanning = false;
  try {
    const result = await call('scan', { mode: state.connMode });
    state.devices = Array.isArray(result?.devices) ? result.devices : [];
    // 只有一个候选时直接选中，否则「连接」按钮会一直是灰的，看起来像点不动
    if (state.devices.length === 1 && !state.devices.some((d) => d.address === state.device?.address)) {
      state.device = state.devices[0];
    }
    renderDeviceList();
    renderConnectionState();
  } catch (error) {
    log('err', `扫描失败：${error.message}`);
    toast(`扫描失败：${error.message}`, 'err');
  } finally {
    el.scanButton.disabled = false;
    el.scanButton.textContent = nearbyScanning ? '附近扫描中…' : '扫描 / 刷新';
  }
}

function renderDeviceList() {
  el.deviceList.innerHTML = '';
  for (const device of state.devices) {
    const unusable = device.usable === false;
    const row = document.createElement('div');
    row.className = 'device-row';
    if (unusable) {
      // 地址全零的占位口，点连接必然超时——提前置灰，别让人白试
      row.classList.add('disabled');
    }
    if (state.device && state.device.address === device.address) {
      row.classList.add('selected');
    }

    const nameWrap = document.createElement('div');
    nameWrap.className = 'device-row-name';
    const name = document.createElement('strong');
    name.textContent = device.name || '(未命名)';
    const addr = document.createElement('small');
    addr.textContent = device.address || '';
    nameWrap.append(name, addr);

    const tag = document.createElement('span');
    tag.className = 'device-row-tag';
    tag.textContent = unusable ? '不可用' : device.bonded ? '已配对' : '未配对';

    row.append(nameWrap, tag);
    row.addEventListener('click', () => {
      if (unusable) {
        return;
      }
      state.device = device;
      renderDeviceList();
      // 选中设备后必须刷新按钮可用态，否则「连接」一直是扫描完成时的禁用状态
      renderConnectionState();
    });

    el.deviceList.append(row);
  }
}

async function connectDevice() {
  if (!state.device) {
    toast('请先选择一个设备', 'err');
    return;
  }

  el.connectButton.disabled = true;
  el.scanButton.disabled = true;
  setStatus('connecting', '连接中…');
  if (bridgeKind === 'proxy' || bridgeKind === 'serial') {
    // 蓝牙 SPP 的 open() 要发起 RFCOMM 连接，3~6 秒属正常；先说明，免得以为卡死
    log('sys', `正在打开 ${state.device.address || state.device.name}（蓝牙端口通常需要 3~6 秒）…`);
  }

  try {
    const result = await call('connect', {
      mode: state.connMode,
      device: state.device,
    });
    state.connected = true;
    log('sys', `已连接 ${result?.label ?? state.device.name}`);
    setStatus('connected', `已连接 ${result?.label ?? state.device.name}`);

    startStreaming();
    renderConnectionState();
    renderSlamState();
  } catch (error) {
    log('err', `连接失败：${error.message}`);
    toast(`连接失败：${error.message}`, 'err');
    setStatus('error', '连接失败');
    state.connected = false;
    renderConnectionState();
  } finally {
    el.connectButton.disabled = false;
    el.scanButton.disabled = false;
  }
}

async function disconnectDevice() {
  stopMotion('主动断开');
  try {
    await call('disconnect', { mode: state.connMode });
  } catch (error) {
    log('err', `断开时出错：${error.message}`);
  }
  handleDisconnected('用户断开');
}

function handleDisconnected(reason) {
  clearSlamPending();
  state.connected = false;
  state.telemetrySilent = false;
  state.telemetryEverSeen = false;
  state.prevFlags = 0;
  state.telemetry = { v: 0, w: 0, batt: null, slam: 0, pts: 0, flags: 0 };
  stopStreaming();
  rxBuffer = '';
  setStatus('idle', '未连接');
  resetHandle(el.wheelKnob);
  el.wheel.classList.remove('is-dragging');
  stickActive = false;
  state.v = 0;
  state.w = 0;
  renderReadouts();
  renderTelemetry();
  renderConnectionState();
  renderSlamState();
  if (reason) {
    toast(reason, 'err');
  }
}

function renderConnectionState() {
  el.connectButton.disabled = state.connected || !state.device;
  el.disconnectButton.disabled = !state.connected;
  el.connectButton.textContent = state.connected ? '已连接' : '连接';
}

function setStatus(kind, label) {
  el.globalStatusDot.className = `pulse-indicator status-${kind}`;
  el.headerLabelText.textContent = label;
}

// =============================================================================
// 数据收发
// =============================================================================
function startStreaming() {
  stopStreaming();
  lastTelemetryAt = Date.now();
  state.telemetrySilent = false;
  state.telemetryEverSeen = false;
  state.prevFlags = 0;
  linkStats.good = 0;
  linkStats.bad = 0;
  linkStats.tail = 0;
  tailExtra = 0;
  frameFailures = 0;
  pollutedFrames = 0;
  tFormatBad = 0;
  tRangeBad = 0;
  sFormatBad = 0;
  longSilenceNoted = false;
  resyncs = 0;
  rxBuffer = '';
  linkStatsAt = Date.now();

  sendTimer = setInterval(() => {
    if (!state.connected) {
      return;
    }
    sendMotionFrame();
  }, SEND_INTERVAL_MS);

  // 超时单独一个 250ms 的定时器。
  // 原来挂在 1 秒的心跳定时器上：阈值 3 秒 + 1 秒轮询，最坏要到第 4 秒才报，
  // 用户看到的「4 秒没收到」其实就是这么来的，和真实的静默时长差了一截。
  timeoutTimer = setInterval(checkTelemetryTimeout, 250);

  heartbeatTimer = setInterval(() => {
    if (!state.connected) {
      return;
    }
    // 有运动指令时不需要心跳，省带宽
    if (state.v === 0 && state.w === 0) {
      // 心跳也必须递增序号：协议 6.3 要求 seq 单调递增，
      // 复用同一个号会被车端当重复帧丢弃，进而误触发看门狗。
      state.seq = (state.seq + 1) % SEQ_MOD;
      sendLine(encodeFrame('H', [seqField()]));
    }

    // 每 5 秒报一次链路质量。正常时也给一行，否则「0 个坏帧」和
    // 「根本没在统计」在日志里长得一样，没法拿来做对比实验。
    if (Date.now() - linkStatsAt >= 5000) {
      linkStatsAt = Date.now();
      const total = linkStats.good + linkStats.bad;
      if (total > 0) {
        const tailNote = linkStats.tail > 0 ? `，帧尾多字节 ${linkStats.tail}` : '';
        if (linkStats.bad === 0) {
          log('sys', `最近 5s 收帧 ${total}，全部通过${tailNote}`);
        } else {
          const pct = Math.round((linkStats.bad / total) * 100);
          log('err', `最近 5s 收帧 ${total}，不合格 ${linkStats.bad}（${pct}%）${tailNote}`);
        }
      } else {
        // 静默期也必须留一行。原来 total=0 就什么都不打，于是 3 秒空白
        // 在日志里完全没有痕迹，看起来像「刚收完帧就报没收到」。
        const gapMs = Date.now() - lastTelemetryAt;
        const gap = (gapMs / 1000).toFixed(1);
        log('err', `最近 5s 收帧 0，车端静默（距最后一次收帧 ${gap}s，最后时刻 ${fmtClock(lastTelemetryAt)}）`);
        // 静默超过 10 秒仍然零字节，且端口没抛异常：这是「对端消失」的特征，
        // 不是 App 读不动。给一次可执行的排查方向，别让人继续看日志猜。
        if (!longSilenceNoted && gapMs > 10000) {
          longSilenceNoted = true;
          log('sys', '端口仍打开但持续无数据：两种可能。① 选错了串口（蓝牙串口在浏览器里没有名字，容易选到「传入」口或别的设备）——重选一次；② 对端停止发送，先看模块指示灯：灭或闪 = 掉电/复位（查是否与电机共用电源、就近加 100μF+0.1μF）；常亮 = 模块还在，查 STM32 的 TX 与共地');
        }
      }
      linkStats.good = 0;
      linkStats.bad = 0;
      linkStats.tail = 0;
    }
  }, HEARTBEAT_INTERVAL_MS);
}

function stopStreaming() {
  if (sendTimer) {
    clearInterval(sendTimer);
    sendTimer = null;
  }
  if (heartbeatTimer) {
    clearInterval(heartbeatTimer);
    heartbeatTimer = null;
  }
  if (timeoutTimer) {
    clearInterval(timeoutTimer);
    timeoutTimer = null;
  }
}

function sendMotionFrame() {
  const v = Math.round(state.v * 100);
  const w = Math.round(state.w * 100);
  if (v === 0 && w === 0) {
    // 静止也要发 V。车端看门狗只认 V 帧（H 帧明确「不动指令」），
    // 如果静止只发 1Hz 心跳，300ms 后就进 failsafe —— bit1 会常亮，
    // 日志在「进入/退出 failsafe」之间反复跳，真正的断链反而看不出来。
    // 5Hz（200ms）满足 300ms 判定，且比 20Hz 省四分之三上行。
    const now = Date.now();
    if (now - lastIdleMotionAt < IDLE_MOTION_INTERVAL_MS) {
      return;
    }
    lastIdleMotionAt = now;
  }
  state.seq = (state.seq + 1) % SEQ_MOD;
  // 注意符号：协议 v2 规定 w>0 为左转（逆时针），摇杆右推为负
  sendLine(encodeFrame('V', [
    encodeSigned(v, 3, 100),
    encodeSigned(-w, 3, 300),
    seqField(),
  ]));
}

function sendStopFrame(reason) {
  if (!state.connected) {
    return;
  }
  // 急停不排队、不等待，立即发出
  sendLine(encodeFrame('X'));
  log('sys', `急停（${reason}）`);
}

/** 停车 = 本地归零 + 发急停帧。 */
function stopMotion(reason) {
  const wasMoving = state.v !== 0 || state.w !== 0;
  state.v = 0;
  state.w = 0;
  renderReadouts();
  if (state.connected) {
    sendStopFrame(reason);
  } else if (wasMoving) {
    log('sys', `停车（${reason}）`);
  }
}

async function sendLine(line) {
  if (!state.connected) {
    return;
  }
  try {
    await call('sendText', { mode: state.connMode, text: line + '\n' });
    flashLed('tx');
    // 运动帧 5~20Hz，逐条打会把日志冲干净——诊断坏帧时最需要的那几行
    // 会被自己的 TX 挤走。TX 灯已经能看出在不在发，所以只留低频帧的痕迹：
    // 急停 X 和建图 JSON 是事件性的，必须看得见。
    if (!line.startsWith('V') && !line.startsWith('H')) {
      log('tx', line);
    }
  } catch (error) {
    log('err', `发送失败：${error.message}`);
  }
}

function handleIncoming(raw) {
  const chunk = String(raw ?? '');
  if (!chunk) {
    return;
  }
  flashLed('rx');

  // 串口是字节流，一次 read 可能只拿到半行。必须自己缓冲，
  // 否则半个 T 帧会被当成完整帧解析，校验必然失败。
  rxBuffer += chunk;

  let lines = rxBuffer.split('\n');
  // 这里保留残余（lines.pop()），**绝对不能清零**。
  // 清零等于把半个帧扔掉，下一包的开头会被当成新帧首，必然解析失败。
  rxBuffer = lines.pop() ?? '';

  // ---- 换行符丢失时的重同步 ----
  // 「收字节进缓冲、遇 \n 才切帧」只解决分片，它默认 \n 本身是对的。
  // 一旦 0x0A 被读坏（0x0A → 0x8A 这类位错误），这行就永远等不到头，
  // 会把后面几十帧全吞进去——日志里「行长 70」的粘连帧就是这么来的。
  // 所以残余超过「单帧合理长度」就认定 \n 丢了，按帧头切开。
  // 最长合法帧是 JSON save 命令（约 48 字节，中文 msg 约 60），160 足够宽松。
  const RESYNC_LIMIT = 160;
  if (rxBuffer.length > RESYNC_LIMIT) {
    const pending = rxBuffer.length;
    const segs = rxBuffer.split(/(?=[TVXHS],)/).filter(Boolean);
    if (segs.length > 1) {
      rxBuffer = segs.pop() ?? '';   // 最后一段可能还没收完，留回缓冲
      resyncs += 1;
      if (resyncs <= 2 || resyncs % 20 === 0) {
        log('err', `换行符丢失：一次收进 ${pending} 字节无换行，已按帧头切出 ${segs.length} 帧救回（累计 ${resyncs} 次）`);
      }
      lines = lines.concat(segs);    // 中间的都是完整帧，照常解析
    } else {
      // 连帧头都找不到，只可能是整段垃圾
      rxBuffer = '';
      resyncs += 1;
      if (resyncs <= 2 || resyncs % 20 === 0) {
        log('err', `收到 ${pending} 字节无帧头无换行的数据，整段丢弃（累计 ${resyncs} 次）`);
      }
    }
  }

  for (const line of lines) {
    // 去行内所有 CR，不只行尾。协议规定 LF 结尾，CR 只是可选装饰；
    // 当字节流被破坏时 CR 可能落在行中间，只删末尾会让它混进正文，
    // 于是 expected 变成 "89\r" 这种 3 字符串，报错信息反而更难读。
    const trimmed = line.replace(/\r/g, '');
    if (!trimmed) {
      // 空行 = 车端的轻量心跳（只发 \n、不组帧的情况）。
      // 算链路活性，但不算收到了遥测——否则「实测 0.00」会骗人。
      if (state.connected) {
        markLinkAlive();
      }
      continue;
    }
    // 帧尾换行被吃掉时，两帧会粘成一行。按帧头再切一次，至少能救回后面那帧。
    const frames = trimmed.startsWith('{')
      ? [trimmed]
      : trimmed.split(/(?=[TVXHS],)/).filter(Boolean);
    for (const frame of frames) {
      // 原始记录放在最前面：坏帧也必须留，那正是需要复制出来分析的部分。
      rawRecord(frame);
      // 协议帧（V/X/H/T/S）只能是 ASCII。出现高位字节说明流里混进了别的东西：
      // 调试日志、或某个字节被顶了最高位。提示之后**继续往下解析**——不 continue，
      // 让 unwrapBody 的校验诊断有机会说出「多塞了哪个字节」，那才是能定位的信息。
      if (!frame.startsWith('{') && /[^\x00-\x7f]/.test(frame)) {
        pollutedFrames += 1;
        if (pollutedFrames <= 2 || pollutedFrames % 20 === 0) {
          log('err', `收到非 ASCII 数据（协议流被污染，第 ${pollutedFrames} 次，${frame.length} 字节）：${toByteHex(frame)}`);
        }
      }
      // T 帧 10Hz，逐条打会把日志刷满，别的信息全被冲走。
      // 解析照旧每帧都做，只是显示采样到 2Hz。
      if (frame.startsWith('T')) {
        const now = Date.now();
        if (now - lastMotionLogAt < 500) {
          parseIncomingLine(frame);
          continue;
        }
        lastMotionLogAt = now;
      }
      log('rx', frame);
      parseIncomingLine(frame);
    }
  }
}

function parseIncomingLine(line) {
  if (line.startsWith('T')) {
    parseMotionFrame(line);
    return;
  }
  if (line.startsWith('S')) {
    parseStatusFrame(line);
    return;
  }
  if (line.startsWith('{')) {
    try {
      parseJsonFrame(JSON.parse(line));
    } catch {
      log('err', `JSON 解析失败：${line}`);
    }
  }
}

/**
 * 校验并拆字段。失败返回 null（会打下可定位的日志），成功返回逗号分隔的字段数组。
 * T 和 S 共用，避免两套校验逻辑慢慢走样。
 */
/**
 * 校验失败时尽量说清「怎么坏的」，而不只是「坏了」。
 * 只试一种还原：删掉一个不该出现的字节（非 ASCII / 控制字符）后校验是否恢复。
 * 命中就说明是「插入型损坏」——多了一个字节，而不是某个字节的值变了。
 * 这两种病因完全不同：插入通常是链路/接收侧多塞了东西，改值通常是电气或缓冲竞争。
 * 只对非可打印字节尝试，避免 1/256 的巧合误报。
 */
function diagnoseBadBody(body, expected) {
  for (let i = 0; i < body.length; i += 1) {
    const code = body.charCodeAt(i);
    if (code >= 0x20 && code <= 0x7e) {
      continue;
    }
    const cut = body.slice(0, i) + body.slice(i + 1);
    if (checksumOf(cut) === expected) {
      const hex = (code & 0xff).toString(16).toUpperCase().padStart(2, '0');
      return `像多塞了一个字节：删掉第 ${i} 位 0x${hex} 后校验就对上了 → ${cut}`;
    }
  }
  return '';
}

function unwrapBody(line, head) {
  const star = line.lastIndexOf('*');
  if (star < 0) {
    // 没有校验和同样是坏帧，而且更需要 hex——`T,+843,+800,+4Y*jnp`
    // 光看文本根本分不清是数字错还是字符错。
    frameFailures += 1;
    linkStats.bad += 1;
    if (frameFailures <= 2 || frameFailures % 20 === 0) {
      log('err', `${head} 帧缺少校验和（连续第 ${frameFailures} 次，行长 ${line.length}）：${line}`);
      log('err', `实际收到的字节：${toByteHex(line)}`);
    }
    return null;
  }
  const body = line.slice(0, star);
  // 校验位固定 2 位十六进制，**必须截断到 2 位**。
  // 之前取的是 `*` 之后的全部字符：只要帧尾多出一个字节（最常见是 \r 被位错误
  // 读成 0x95 / 0x4F），expected 就变成 3 个字符，好帧被当成坏帧。
  // 「算出 87，帧内写的是 87D，行长 17」就是这么来的——那条帧本身完全正确。
  const tail = line.slice(star + 1).toUpperCase();
  const expected = tail.slice(0, 2);
  const extra = tail.slice(2);
  const actual = checksumOf(body);

  if (actual !== expected) {
    // 只报「不一致」没用——必须看到实际收到的字节，才能判断是丢字节、
    // 混进别的文本，还是行首被上一帧的残留污染。
    frameFailures += 1;
    linkStats.bad += 1;
    if (frameFailures <= 2 || frameFailures % 20 === 0) {
      const tailNote = extra.length ? `，帧尾另有 ${extra.length} 字节` : '';
      log('err', `${head} 帧校验失败（连续第 ${frameFailures} 次）：算出 ${actual}，帧内写的是 ${expected}，行长 ${line.length}${tailNote}`);
      const hint = diagnoseBadBody(body, expected);
      if (hint) {
        log('err', hint);
      }
      log('err', `实际收到的字节：${toByteHex(line)}`);
    }
    return null;
  }

  // 2 位校验通过 = 正文可信（单字节错误一定改变累加和）。
  // 剩下只可能有一种情况：帧尾多了字节。多 1~2 个属于「\r 被读坏」这类
  // 位级毛刺，数据本身可用，收下但计数；多更多说明是粘帧或整体错位，不能信。
  if (extra.length > 0) {
    if (extra.length > 2) {
      frameFailures += 1;
      linkStats.bad += 1;
      if (frameFailures <= 2 || frameFailures % 20 === 0) {
        log('err', `${head} 帧尾多出 ${extra.length} 字节，疑似粘帧，整帧丢弃：${toByteHex(line)}`);
      }
      return null;
    }
    tailExtra += 1;
    linkStats.tail += 1;
    if (tailExtra <= 2 || tailExtra % 20 === 0) {
      log('err', `${head} 帧尾多 ${extra.length} 字节（累计 ${tailExtra} 次，数据已采用）：${toByteHex(line)}`);
    }
  }

  frameFailures = 0;
  // good 必须在「帧头与字段都通过」之后才加。
  // 原来在校验和通过时就 +1，于是「帧头不对」这类帧既算 good 又什么都没解析，
  // 屏幕上就会出现「最近 5s 全部通过」和「这期间一帧都没收到」同时成立——
  // 那不是矛盾，是两个计数器统计的不是同一件事。
  if (!body.startsWith(`${head},`)) {
    linkStats.bad += 1;
    log('err', `${head} 帧帧头不对（应为 "${head},"）：${toByteHex(line)}`);
    return null;
  }
  linkStats.good += 1;
  return body.slice(2).split(',');
}

/** 任一状态帧到达都算「车端活着」，顺带把静默告警清掉。 */
/**
 * 只刷新「链路还活着」，不认为有遥测数据。
 * 对应车端「轻量心跳」模式：只发一个换行，不组 T/S 帧。
 * 顶栏会保持「已连接」，但电压、点数、实测速度依然是 --。
 */
function markLinkAlive() {
  lastTelemetryAt = Date.now();
  // 数据回来了，长静默的「已提示过」要复位，下次再断还能提示一次
  longSilenceNoted = false;
  if (state.telemetrySilent) {
    state.telemetrySilent = false;
    setStatus('connected', `已连接 ${state.device?.name ?? ''}`.trim());
    log('sys', '车端回传已恢复');
  }
}

function markAlive() {
  markLinkAlive();
  state.telemetryEverSeen = true;
  // 只有「一帧校验通过」才算污染真正消失，下次再坏要重新详报。
  // 放在 markLinkAlive 里是错的：空行心跳也会调它，导致计数永远停在「第 1 次」，
  // 日志里就看不出问题持续多久了。
  pollutedFrames = 0;
}

/** T 帧：实测速度 + 状态位，10Hz。 */
function parseMotionFrame(line) {
  const parts = unwrapBody(line, 'T');
  if (!parts) {
    return;
  }
  if (parts.length !== 3) {
    tFormatBad += 1;
    linkStats.bad += 1;
    if (tFormatBad <= 2 || tFormatBad % 100 === 0) {
      log('err', `T 帧字段数应为 3，实际 ${parts.length}（第 ${tFormatBad} 次）：${line}`);
    }
    return;
  }
  let v = Number(parts[0]);
  let w = Number(parts[1]);
  const flags = Number.parseInt(parts[2], 16);
  if (!Number.isFinite(v) || !Number.isFinite(w) || !Number.isFinite(flags)) {
    tFormatBad += 1;
    linkStats.bad += 1;
    if (tFormatBad <= 2 || tFormatBad % 100 === 0) {
      log('err', `T 帧字段非法（第 ${tFormatBad} 次）：${line}`);
    }
    return;
  }
  if (v < -100 || v > 100 || w < -300 || w > 300) {
    // T 帧是**上报**不是指令，越界不构成安全风险（不会拿它去驱动电机）。
    // 原来越界就 return，等于把整帧扔掉、连带不刷新链路活性——
    // 车端明明在发，App 却 3 秒后报「无响应」。所以改成钳位后照常接受，
    // 只记一次告警说明这台车跑出了协议量程。
    tRangeBad += 1;
    if (tRangeBad <= 2 || tRangeBad % 100 === 0) {
      log('err', `实测速度超出协议量程（第 ${tRangeBad} 次）：v=${v}（±100）w=${w}（±300），显示已钳位`);
    }
    v = Math.max(-100, Math.min(100, v));
    w = Math.max(-300, Math.min(300, w));
  }

  markAlive();
  state.telemetry = { ...state.telemetry, v: v / 100, w: w / 100, flags };
  noteFlags(flags);
  renderTelemetry();
}

/** S 帧：电池 / 建图 / 点数，1Hz。 */
function parseStatusFrame(line) {
  const parts = unwrapBody(line, 'S');
  if (!parts) {
    return;
  }
  if (parts.length !== 3) {
    sFormatBad += 1;
    linkStats.bad += 1;
    if (sFormatBad <= 2 || sFormatBad % 100 === 0) {
      log('err', `S 帧字段数应为 3，实际 ${parts.length}（第 ${sFormatBad} 次）：${line}`);
    }
    return;
  }
  const batt = Number(parts[0]);
  const slam = Number(parts[1]);
  const pts = Number(parts[2]);
  if (!Number.isFinite(batt) || !Number.isFinite(slam) || !Number.isFinite(pts)) {
    sFormatBad += 1;
    linkStats.bad += 1;
    if (sFormatBad <= 2 || sFormatBad % 100 === 0) {
      log('err', `S 帧字段非法（第 ${sFormatBad} 次）：${line}`);
    }
    return;
  }
  if (batt < 0 || batt > 999 || slam < 0 || slam > 3 || pts < 0 || pts > 99999) {
    sFormatBad += 1;
    linkStats.bad += 1;
    if (sFormatBad <= 2 || sFormatBad % 100 === 0) {
      log('err', `S 帧超出协议范围（第 ${sFormatBad} 次）：${line}`);
    }
    return;
  }

  markAlive();
  state.telemetry = { ...state.telemetry, batt, slam, pts };

  if (slam === 1 && !state.slamElapsedStart) {
    state.slamElapsedStart = Date.now();
  }
  if (slam === 3) {
    state.slamElapsedFrozen = Date.now();
  }

  // S 帧也是「反馈帧」：回执丢了的时候，靠它把「已生效」补上
  matchSlamFeedback(slam);

  renderTelemetry();
  renderSlamState();
}

/** 状态位变化只在跳变时报一次，避免 10Hz 刷屏。 */
function noteFlags(flags) {
  const prev = state.prevFlags ?? 0;
  if (flags & FLAG_FAILSAFE && !(prev & FLAG_FAILSAFE)) {
    log('sys', '车端 failsafe 停车（V 超时或收到 X）');
  }
  if (!(flags & FLAG_FAILSAFE) && prev & FLAG_FAILSAFE) {
    log('sys', '车端已退出 failsafe');
  }
  if (flags & FLAG_REMOTE && !(prev & FLAG_REMOTE)) {
    log('sys', '车端进入遥控模式');
  }
  if (!(flags & FLAG_REMOTE) && prev & FLAG_REMOTE) {
    log('sys', '车端退出了遥控模式');
  }
  if (!(flags & FLAG_IMU) && prev & FLAG_IMU) {
    log('err', '车端 IMU 数据已过期，航向不再更新');
  }
  state.prevFlags = flags;
}

function parseJsonFrame(frame) {
  // "ok" 是早期固件对 ack 的写法，同样只表示命令已受理。
  if (frame.t === 'ack' || frame.t === 'ok' || frame.t === 'err') {
    if (frame.t === 'err') {
      log('err', `车端错误：${frame.msg ?? '未知'}`);
    }
    return;
  }
  // 车端在建图模式变化时主动推 {"t":"slam","state":0..3}。
  // 它比 1Hz 的 S 帧到得早，用它可以立刻刷新徽章和按钮；
  // 不做处理的话，这条事件会以「未处理的事件」刷在日志里。
  if (frame.t === 'slam') {
    const mode = Number(frame.state);
    if (Number.isInteger(mode) && mode >= 0 && mode <= 3) {
      if (mode !== state.telemetry.slam) {
        state.telemetry = { ...state.telemetry, slam: mode };
        if (mode === 1 && !state.slamElapsedStart) {
          state.slamElapsedStart = Date.now();
        }
        if (mode === 3) {
          state.slamElapsedFrozen = Date.now();
        }
        renderTelemetry();
        renderSlamState();
        log('sys', `车端建图模式：${SLAM_LABELS[mode] ?? mode}`);
      }
      matchSlamFeedback(mode);
      return;
    }
  }
  log('sys', `未处理的事件：${JSON.stringify(frame)}`);
}

function renderTelemetry() {
  const t = state.telemetry;
  // 大数字是「指令」（跟手），这里只更新「实测」小字。
  // 两者写同一元素会互相覆盖：10Hz 的 T 帧会把摇杆 20Hz 的即时反馈冲掉。
  const seen = state.telemetryEverSeen;
  if (el.actualV) {
    el.actualV.textContent = seen ? `实测 ${t.v.toFixed(2)}` : '实测 --';
  }
  if (el.actualW) {
    el.actualW.textContent = seen ? `实测 ${t.w.toFixed(2)}` : '实测 --';
  }
  // batt=0 是协议约定的「未知」（车端还没接电池采样），不能显示成 0.0V 误导用户
  el.readoutBatt.textContent =
    t.batt ? `${(t.batt / 10).toFixed(1)}V` : '--';
  el.readoutPts.textContent = String(t.pts ?? '--');
}

/** 时间点格式化成 HH:MM:SS.mmm。告警里必须带绝对时刻，否则「3.1s 前」无从对照。 */
function fmtClock(ms) {
  const d = new Date(ms);
  const p = (n, w) => String(n).padStart(w, '0');
  return `${p(d.getHours(), 2)}:${p(d.getMinutes(), 2)}:${p(d.getSeconds(), 2)}.${p(d.getMilliseconds(), 3)}`;
}

/**
 * 长静默的判定提示只打一次。
 * 端口没抛异常、却一直零字节，说明「对端不发」而不是「本地读失败」——
 * Windows 的蓝牙虚拟串口在远端断开时不会报错，read() 只是永远等不到数据，
 * 所以只能靠这个组合来区分，提示里要直接说清楚该去看哪里。
 * （声明放在计数器区，这里只留说明。）
 */

function checkTelemetryTimeout() {
  if (!state.connected) {
    return;
  }
  const silent = Date.now() - lastTelemetryAt;
  if (silent <= STATE_FRAME_TIMEOUT_MS) {
    return;
  }
  // 只在刚越过阈值时报一次：原来每秒都打一行，日志会被刷满，
  // 而且用户会把「车端 15s 无状态回传」误读成"15 秒后才触发"。
  if (state.telemetrySilent) {
    return;
  }
  state.telemetrySilent = true;
  const seconds = (silent / 1000).toFixed(1);
  // 分清三种完全不同的情况，处理方向各不一样：
  //   1) 一帧都没收到            → 链路/车端停了
  //   2) 收到了但校验失败        → 字节在线上被打坏（物理层）
  //   3) 收到了但字段格式不对    → 车端组帧有问题（车端软件）
  // 注：数值越界不再算「不可用」——T 帧是上报，越界钳位后照常计入活性。
  const why = sFormatBad > 0
    ? `这期间 ${sFormatBad} 帧 S 帧字段不对被丢弃`
    : tFormatBad > 0
      ? `这期间 ${tFormatBad} 帧 T 帧字段格式不对被丢弃`
      : frameFailures > 0
        ? `这期间连续 ${frameFailures} 帧校验失败（字节在传输中被改坏）`
        : '这期间一帧都没收到';
  // 后半句是这次的教训：链路日志每行只有内容、没有时间戳，
  // 静默的几秒在屏幕上是空白，看起来就像「刚还在收帧，下一秒就说没收到」。
  const when = `最后一帧在 ${fmtClock(lastTelemetryAt)}`;
  if (state.telemetryEverSeen) {
    // 收到过 T/S 又停了：这才是真故障
    setStatus('error', '车端无响应');
    log('err', `已 ${seconds}s 没有可用的状态帧（T/S）：${why}；${when}`);
    // 在「记录」页留一条分隔标记。那里是原样留档、导出给人看的，
    // 光看帧列表看不出静默从哪一刻开始，复制出去后也难对齐时间线。
    rawRecord(`⟪静默开始：最后一帧 ${fmtClock(lastTelemetryAt)}，此后 ${seconds}s 无数据⟫`);
  } else {
    // 从连上到现在一次都没成功过：多半是车端还没实现协议，链路本身是好的
    setStatus('idle', '车端未上报');
    log('sys', `链路已建立，但车端没发过可用的状态帧（T/S，已 ${seconds}s）：${why}。TX 灯在闪说明链路正常；车端还没实现协议时这是预期状态`);
  }
  // 这几个是「本次告警周期内」的统计，报完就归零，避免下次拿旧数字说事
  tRangeBad = 0;
  tFormatBad = 0;
  sFormatBad = 0;
}

function flashLed(which) {
  const led = which === 'tx' ? el.txLed : el.rxLed;
  if (!led) {
    return;
  }
  led.classList.add('on');
  clearTimeout(led._timer);
  led._timer = setTimeout(() => led.classList.remove('on'), 90);
}

// =============================================================================
// 日志
// =============================================================================
function setLogMode(hex) {
  state.logHex = hex;
  el.logModeText.classList.toggle('active', !hex);
  el.logModeHex.classList.toggle('active', hex);
  el.logOutput.innerHTML = '';
  for (const entry of state.logLines) {
    el.logOutput.append(renderLogLine(entry));
  }
}

function log(kind, text) {
  const entry = { kind, text, at: Date.now() };
  state.logLines.push(entry);
  if (state.logLines.length > 400) {
    state.logLines.shift();
    el.logOutput.firstChild?.remove();
  }
  el.logOutput.append(renderLogLine(entry));
  el.logOutput.scrollTop = el.logOutput.scrollHeight;
}

function renderLogLine(entry) {
  const line = document.createElement('div');
  line.className = `log-line ${entry.kind}`;
  if (state.logHex && entry.kind !== 'sys') {
    line.textContent = toHex(entry.text);
  } else {
    line.textContent = entry.text;
  }
  return line;
}

function toHex(text) {
  const bytes = new TextEncoder().encode(text);
  return Array.from(bytes)
    .map((b) => b.toString(16).padStart(2, '0').toUpperCase())
    .join(' ');
}

// =============================================================================
// 原始接收记录（独立页面 rawPage）
//
// 链路日志是给人看摘要用的：T 帧采样到 2Hz、连续失败限流、上限 400 条。
// 但排查坏帧恰恰要「一条不漏」，所以这里另存一份：
//   · 不采样、不限流，切出什么记什么（好帧坏帧都留）
//   · 上限 5000 行，超出丢最早的
//   · 用 textarea 承载 —— 天然可全选复制，10Hz 追加也不会拖慢 DOM
// =============================================================================

function rawRecord(text) {
  // 记录是附属功能，**绝不能让它影响解析**。
  // 如果这里抛异常，handleIncoming 的循环会中断，后面的 parseIncomingLine
  // 一个都不会执行——表现就是「解析全没了」。所以整体包住，出错只停记录。
  try {
    if (rawPaused || !text) {
      return;
    }
    rawEntries.push({ at: Date.now(), text });
    rawChars += text.length + 1;
    // 双上限：行数控制条数，字符数防止超长垃圾行把内存吃满。
    while (rawEntries.length > RAW_MAX_LINES || (rawChars > RAW_MAX_CHARS && rawEntries.length > 1)) {
      const old = rawEntries.shift();
      rawChars -= old.text.length + 1;
    }
    rawDirty = true;
  } catch (error) {
    // 静默失败：宁可少记一行，也不能让一帧解析被吞掉
  }
}

function rawFormat(entry, withStamp, withHex) {
  let line = entry.text;
  // 含非 ASCII 的**帧**就是坏帧。这些字节在文本里会显示成 «、ÿ、˜ 之类的字形
  // （0xAB → « 是 Latin-1 的正常映射，不是乱码），光看文本判断不了坏在哪，
  // 所以在行尾附一份真实字节，复制出来直接能对照。
  // 只处理以帧头开头的内容：我们自己插入的「静默开始」标记是中文，
  // 给它附 hex 毫无意义，只会让那一行变得没法读。
  if (withHex && /^[TSVXH{]/.test(line) && /[^\x00-\x7f]/.test(line)) {
    line = `${line}  ⟵ ${toByteHex(line)}`;
  }
  if (!withStamp) {
    return line;
  }
  const d = new Date(entry.at);
  const p = (n, w) => String(n).padStart(w, '0');
  return `[${p(d.getHours(), 2)}:${p(d.getMinutes(), 2)}:${p(d.getSeconds(), 2)}.${p(d.getMilliseconds(), 3)}] ${line}`;
}

/**
 * 只在页面可见时重建 textarea。不可见时保留 dirty，切回来立刻补上，
 * 这样 10Hz 的数据不会在后台白白触发几十次重排。
 */
function rawRender() {
  const out = el.rawOutput;
  if (!out || out.offsetHeight === 0) {
    return;
  }
  const withStamp = el.rawTimestamp ? el.rawTimestamp.checked : true;
  const withHex = el.rawHexMark ? el.rawHexMark.checked : true;
  const modeKey = `${withStamp ? 1 : 0}${withHex ? 1 : 0}`;
  if (!rawDirty && rawBuiltWithStamp === modeKey) {
    return;
  }
  rawDirty = false;
  rawBuiltWithStamp = modeKey;

  const atBottom = out.scrollTop + out.clientHeight >= out.scrollHeight - 32;
  out.value = rawEntries.map((e) => rawFormat(e, withStamp, withHex)).join('\n');
  if (el.rawCount) {
    el.rawCount.textContent = `${rawEntries.length} 行`;
  }
  if (atBottom) {
    out.scrollTop = out.scrollHeight;
  }
}

function bindRawPage() {
  if (!el.rawOutput) {
    return;
  }

  el.rawCopyButton.addEventListener('click', async () => {
    const text = el.rawOutput.value;
    if (!text) {
      toast('还没有记录', 'err');
      return;
    }
    let copied = false;
    // 首选 Clipboard API（localhost 是安全上下文，网页端可用）
    try {
      if (navigator.clipboard?.writeText) {
        await navigator.clipboard.writeText(text);
        copied = true;
      }
    } catch (error) {
      copied = false;
    }
    // 兜底：WebView / 非安全上下文里 Clipboard API 不可用，退回选区复制
    if (!copied) {
      try {
        el.rawOutput.focus();
        el.rawOutput.select();
        copied = document.execCommand('copy');
        // 只在真的复制成功时才收起选区；失败要留着全选，让用户直接按 Ctrl+C
        if (copied) {
          el.rawOutput.setSelectionRange(text.length, text.length);
        }
      } catch (error) {
        copied = false;
      }
    }
    if (el.rawTip) {
      el.rawTip.textContent = copied
        ? `已复制 ${rawEntries.length} 行`
        : '已全选，按 Ctrl+C（手机上长按选区→复制）';
    }
    toast(copied ? '已复制到剪贴板' : '已全选，请按 Ctrl+C 复制', copied ? 'ok' : 'err');
  });

  el.rawClearButton.addEventListener('click', () => {
    const n = rawEntries.length;
    rawEntries = [];
    rawChars = 0;
    rawDirty = true;
    if (el.rawCount) {
      el.rawCount.textContent = '0 行';
    }
    if (el.rawTip) {
      el.rawTip.textContent = n ? `已清空 ${n} 行` : '本来就是空的';
    }
    rawRender();
    el.rawOutput.value = '';
  });

  el.rawPauseButton.addEventListener('click', () => {
    rawPaused = !rawPaused;
    el.rawPauseButton.textContent = rawPaused ? '已暂停' : '记录中';
    el.rawPauseButton.classList.toggle('active', !rawPaused);
    if (el.rawTip) {
      el.rawTip.textContent = rawPaused ? '暂停中：期间收到的数据不会记录' : '已恢复记录';
    }
  });

  el.rawTimestamp.addEventListener('change', () => {
    rawDirty = true;
    rawRender();
  });

  el.rawHexMark.addEventListener('change', () => {
    rawDirty = true;
    rawRender();
  });

  setInterval(rawRender, 300);
}

// =============================================================================
// 提示条
// =============================================================================
function toast(message, kind) {
  const node = document.createElement('div');
  node.className = `toast ${kind ?? ''}`;
  node.textContent = message;
  el.toastLayer.append(node);
  setTimeout(() => node.remove(), 2600);
}

// =============================================================================
// 启动
// =============================================================================
init();

// 每秒刷新计时器显示
setInterval(() => {
  if (state.tab === 'slamPage') {
    renderElapsed();
  }
}, 1000);
