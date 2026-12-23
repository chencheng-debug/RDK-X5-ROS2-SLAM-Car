/**
 * 原生桥接层。
 *
 * 契约与原生 AppLinkAndroid 一致（沿用前作已验证的协议，原生侧照此实现即可）：
 *
 *   前端 → 原生   AppLinkAndroid.postMessage(JSON.stringify({ id, type, payload }))
 *   原生 → 前端   { id, ok, result }        // 应答，与请求 id 对应
 *                 { event: "data", data }   // 上行数据推送
 *                 { event: "disconnect" }   // 链路断开
 *
 * 原生通过 window.__slamcarDispatch(jsonString) 把消息推回前端。
 *
 * 非 Android 环境（浏览器调试）自动降级为模拟实现，见 mockNative()。
 */

const BRIDGE_NAME = 'AppLinkAndroid';
const DISPATCH_NAME = '__slamcarDispatch';

let bridgeImpl = null;
let nextRequestId = 1;
const pending = new Map();
const dataHandlers = new Set();
const disconnectHandlers = new Set();
const logHandlers = new Set();
const deviceHandlers = new Set();

function installDispatch() {
  if (window[DISPATCH_NAME]) {
    return;
  }
  window[DISPATCH_NAME] = (raw) => {
    let message;
    try {
      message = typeof raw === 'string' ? JSON.parse(raw) : raw;
    } catch (error) {
      console.warn('无法解析原生消息', error);
      return;
    }
    handleMessage(message);
  };
}

function handleMessage(message) {
  if (!message) {
    return;
  }

  if (message.event === 'data') {
    dataHandlers.forEach((handler) => handler(String(message.data ?? '')));
    return;
  }

  if (message.event === 'disconnect') {
    disconnectHandlers.forEach((handler) => handler(message.error || '链路已断开'));
    return;
  }

  // 原生链路事件（MTU、GATT profile、失败详情），只进日志面板，不影响状态机
  if (message.event === 'log') {
    logHandlers.forEach((handler) =>
      handler(String(message.level || 'sys'), String(message.text ?? '')),
    );
    return;
  }

  if (!Number.isInteger(message.id)) {
    return;
  }

  const entry = pending.get(message.id);
  if (!entry) {
    return;
  }
  pending.delete(message.id);

  if (message.ok) {
    entry.resolve(message.result ?? {});
  } else {
    entry.reject(new Error(message.error || '原生操作失败'));
  }
}

/** 发一个请求给原生层，返回 Promise。 */
export function call(type, payload = {}) {
  const id = nextRequestId++;
  return new Promise((resolve, reject) => {
    pending.set(id, { resolve, reject });
    try {
      bridgeImpl.postMessage(JSON.stringify({ id, type, payload }));
    } catch (error) {
      pending.delete(id);
      reject(error);
    }
  });
}

export function onData(handler) {
  dataHandlers.add(handler);
  return () => dataHandlers.delete(handler);
}

export function onDisconnect(handler) {
  disconnectHandlers.add(handler);
  return () => disconnectHandlers.delete(handler);
}

export function onLog(handler) {
  logHandlers.add(handler);
  return () => logHandlers.delete(handler);
}

/**
 * 设备列表增量更新（目前仅本机串口代理用）：
 * 扫码先立刻返回已配对串口，附近蓝牙设备随后陆续到达时通过它推送整份列表。
 * handler({ devices, scanning, added })
 */
export function onDevices(handler) {
  deviceHandlers.add(handler);
  return () => deviceHandlers.delete(handler);
}

function emitDevices(payload) {
  deviceHandlers.forEach((handler) => {
    try {
      handler(payload);
    } catch (error) {
      console.warn('设备列表监听器出错', error);
    }
  });
}

export function isNativeAvailable() {
  return Boolean(bridgeImpl) && !bridgeImpl.isMock;
}

/** 探测本机串口代理：只有预览服务器会应答这个端点。 */
async function probeProxy() {
  try {
    const res = await fetch('/api/hello', { cache: 'no-store' });
    if (!res.ok) {
      return false;
    }
    const data = await res.json();
    return Boolean(data && data.proxy);
  } catch {
    return false;
  }
}

/** 初始化：优先用真原生，否则挂模拟实现以便纯浏览器调试 UI。 */
export async function initBridge() {
  installDispatch();

  const native = globalThis?.[BRIDGE_NAME];
  if (native && typeof native.postMessage === 'function') {
    bridgeImpl = native;
    document.documentElement.classList.add('is-android-app');
    return { native: true, kind: 'native' };
  }

  // 浏览器端按「能拿到最好的体验」排序：
  //   本机串口代理（能列出 HC-04 这种名字）> Web Serial（要盲选 COM 口）
  //   > Web Bluetooth（只有 BLE 设备）
  const params = new URLSearchParams(location.search);
  const forced = params.get('transport');
  const hasSerial = 'serial' in navigator;
  const hasBluetooth = 'bluetooth' in navigator;

  if (forced === 'mock') {
    bridgeImpl = createMockNative();
    return { native: false, kind: 'mock' };
  }
  if (forced === 'ble') {
    if (hasBluetooth) {
      bridgeImpl = createBluetoothNative();
      return { native: true, kind: 'ble' };
    }
    bridgeImpl = createMockNative();
    return { native: false, kind: 'mock', bluetoothUnsupported: true };
  }
  if (forced === 'proxy') {
    if (await probeProxy()) {
      bridgeImpl = createProxyNative();
      return { native: true, kind: 'proxy' };
    }
    bridgeImpl = createMockNative();
    return { native: false, kind: 'mock', proxyUnsupported: true };
  }
  if (forced === 'serial') {
    // 明确要求串口却拿不到 navigator.serial：不能静默退回模拟层，
    // 否则用户会以为"连上了"，实际收到的是假数据。
    if (hasSerial) {
      bridgeImpl = createSerialNative();
      return { native: true, kind: 'serial' };
    }
    bridgeImpl = createMockNative();
    return { native: false, kind: 'mock', serialUnsupported: true };
  }

  if (await probeProxy()) {
    bridgeImpl = createProxyNative();
    return { native: true, kind: 'proxy' };
  }
  if (hasSerial) {
    bridgeImpl = createSerialNative();
    return { native: true, kind: 'serial' };
  }
  // 手机 Chrome 没有 Web Serial，但有 Web Bluetooth：这时默认走 BLE，
  // 否则手机上打开 https 页面也只能看到模拟数据。
  if (hasBluetooth) {
    bridgeImpl = createBluetoothNative();
    return { native: true, kind: 'ble' };
  }

  bridgeImpl = createMockNative();
  return { native: false, kind: 'mock' };
}

/**
 * 运行时切换浏览器端通道。安卓有原生桥接时不走这里（返回 null）。
 *
 * 为什么需要它：连接页本来就有「经典 SPP / BLE」两个模式按钮，语义正好对应
 * 两条通道。让按钮真正切换通道，比让用户改 URL 参数更符合直觉。
 *
 * kind: 'ble' → Web Bluetooth（只认 BLE 模块）
 *       'serial' → Web Serial（经典 SPP 的虚拟 COM 口）
 *       'mock' → 模拟数据
 */
export function switchTransport(kind) {
  if (globalThis?.[BRIDGE_NAME]) {
    return null;
  }
  if (kind === 'ble') {
    if (!('bluetooth' in navigator)) {
      bridgeImpl = createMockNative();
      return { native: false, kind: 'mock', bluetoothUnsupported: true };
    }
    bridgeImpl = createBluetoothNative();
    return { native: true, kind: 'ble' };
  }
  if (kind === 'proxy') {
    bridgeImpl = createProxyNative();
    return { native: true, kind: 'proxy' };
  }
  if (kind === 'serial') {
    if (!('serial' in navigator)) {
      bridgeImpl = createMockNative();
      return { native: false, kind: 'mock', serialUnsupported: true };
    }
    bridgeImpl = createSerialNative();
    return { native: true, kind: 'serial' };
  }
  bridgeImpl = createMockNative();
  return { native: false, kind: 'mock' };
}

// ============================================================================
// 电脑端 Web Serial 通道（Chrome/Edge，localhost 或 https 下可用）
// 用途：在 PC 上直接连 HC-04 的虚拟串口跑真车，验证协议与帧格式，
//       不用反复装 APK。与手机端走同一套帧编码，换成原生桥接即可。
// ============================================================================
// 默认 115200，可用 ?baud=9600 覆盖。
// 车端要是为了抗干扰降低波特率，网页端必须同步，否则一个字节都收不到。
const SERIAL_BAUD = (() => {
  const raw = new URLSearchParams(location.search).get('baud');
  const n = Number(raw);
  return Number.isFinite(n) && n >= 1200 && n <= 921600 ? n : 115200;
})();

/** 建图命令等车端 ack 的时限，与原生 WebBridge 的 ACK_TIMEOUT_MS 一致。 */
const ACK_TIMEOUT_MS = 2000;

function describePort(port) {
  const info = typeof port.getInfo === 'function' ? port.getInfo() : {};
  const vid = info.usbVendorId;
  const pid = info.usbProductId;
  if (vid != null && pid != null) {
    return `USB 串口 ${vid.toString(16).padStart(4, '0')}:${pid.toString(16).padStart(4, '0')}`;
  }
  // 蓝牙虚拟串口没有 VID/PID，Web Serial 也不暴露 COM 号，只能如实说明
  return '虚拟串口（无 USB 标识，通常是蓝牙 SPP）';
}

function createSerialNative() {
  let port = null;
  let writer = null;
  let reader = null;
  let keepReading = false;
  let connected = false;

  /** 建图命令的协议 id，与原生 WebBridge.nextProtocolId 同义：车端原样带回。 */
  let slamSeq = 1;
  /** protocolId → { resolve, reject, timer }，等车端 ack/err。 */
  const pendingSlam = new Map();
  /** ack 专用的行缓冲。前端那份 rxBuffer 我们看不到，这里必须自己攒。 */
  let ackBuf = '';
  /**
   * 超时诊断：这次请求发出后，到底有没有收到 JSON、最后一条长什么样。
   * 没有这两个数，「超时」永远分不清是「车端没回」还是「回了但 id 对不上」，
   * 而这两件事的修法完全相反。
   */
  let jsonSeen = 0;
  let lastJsonLine = '';

  const push = (obj) => window[DISPATCH_NAME]?.(JSON.stringify(obj));

  /**
   * 在收到的字节流里找 {"t":"ack"|"err","id":N}。
   * 只关心 JSON 行，T/S 帧直接跳过——这样即使车上把 ack 和遥测粘在同一包里也能取到。
   */
  function scanAck(text) {
    ackBuf += text;
    if (ackBuf.length > 4096) {
      ackBuf = ackBuf.slice(-2048);
    }
    const lines = ackBuf.split('\n');
    ackBuf = lines.pop() ?? '';
    for (const raw of lines) {
      const line = raw.replace(/\r/g, '').trim();
      if (!line.startsWith('{')) {
        continue;
      }
      jsonSeen += 1;
      lastJsonLine = line;
      let obj;
      try {
        obj = JSON.parse(line);
      } catch {
        continue;
      }
      // 早期固件把回执写成 "t":"ok"，语义与 ack 相同：命令已执行。
      // 只认 "ack" 的话，命令明明生效了，界面却在 2 秒后报「车端应答超时」——
      // 而那时建图已经开始了，看起来就像「超时了但又成功」。
      const isAck = obj.t === 'ack' || obj.t === 'ok';
      const isErr = obj.t === 'err';
      if (!isAck && !isErr) {
        continue;
      }
      const waiter = pendingSlam.get(obj.id);
      if (!waiter) {
        // 迟到或 id 对不上的回执不能静默吞掉，否则这类「执行了却报超时」
        // 永远查不出来。
        push({ event: 'log', level: 'sys', text: `已忽略未匹配的应答（id=${obj.id}，t=${obj.t}），通常是对应请求已超时` });
        continue;
      }
      pendingSlam.delete(obj.id);
      clearTimeout(waiter.timer);
      if (isAck) {
        waiter.resolve(obj);
      } else {
        waiter.reject(new Error(obj.msg || '车端拒绝'));
      }
    }
  }

  /** 断链时把所有等待中的建图请求一起失败，否则前端会干等到超时。 */
  function abortPendingSlam(reason) {
    for (const [, waiter] of pendingSlam) {
      clearTimeout(waiter.timer);
      waiter.reject(new Error(reason));
    }
    pendingSlam.clear();
    ackBuf = '';
  }

  /**
   * 字节 → 字符串，按字节一一对应（0x00..0xFF → U+0000..U+00FF）。
   * 不能用 TextDecoder：它会把手里的非 ASCII 字节折成 U+FFFD，
   * 原始字节永久丢失——而排查协议错帧时，那个字节是唯一线索。
   */
  function bytesToText(bytes) {
    let out = '';
    for (let i = 0; i < bytes.length; i += 1) {
      out += String.fromCharCode(bytes[i]);
    }
    return out;
  }

  async function readLoop() {
    while (port && port.readable && keepReading) {
      reader = port.readable.getReader();
      try {
        for (;;) {
          const { value, done } = await reader.read();
          if (done) {
            break;
          }
          if (value && value.length) {
            const text = bytesToText(value);
            // 先自己扫一遍 ack/err：建图是一问一答，安卓端由原生层等待应答，
            // 网页串口没有原生层，只能在读到数据时就地结算。
            scanAck(text);
            // 逐块推给前端，行重组由 app.js 负责
            push({ event: 'data', data: text });
          }
        }
      } catch (error) {
        if (keepReading && connected) {
          connected = false;
          abortPendingSlam('链路已断开');
          push({ event: 'disconnect', error: error?.message || '串口读取失败' });
        }
      } finally {
        try {
          reader?.releaseLock();
        } catch {
          /* 已释放 */
        }
        reader = null;
      }
    }
  }

  async function closePort() {
    keepReading = false;
    abortPendingSlam('串口已关闭');
    try {
      await reader?.cancel();
    } catch {
      /* 读循环未启动或已结束 */
    }
    try {
      await writer?.close();
    } catch {
      /* 已关闭 */
    }
    writer = null;
    try {
      await port?.close();
    } catch {
      /* 已关闭 */
    }
    connected = false;
  }

  return {
    isMock: false,
    isSerial: true,

    async postMessage(raw) {
      let req;
      try {
        req = JSON.parse(raw);
      } catch {
        return;
      }
      const payload = req.payload ?? {};
      const reply = (result) => push({ id: req.id, ok: true, result });
      const fail = (error) => push({ id: req.id, ok: false, error });

      if (!('serial' in navigator)) {
        fail('当前浏览器不支持 Web Serial，请用 Chrome 或 Edge 打开');
        return;
      }

      switch (req.type) {
        case 'scan': {
          try {
            // 每次都弹选择框：Windows 给每个配对过的蓝牙设备都建了虚拟 COM 口，
            // 而这些口没有 USB VID/PID，事后无法分辨。复用上次授权的口很容易抓错。
            if (connected) {
              await closePort();
              push({ event: 'disconnect', error: '切换串口，已断开' });
            }
            const chosen = await navigator.serial.requestPort();
            port = chosen;
            reply({
              devices: [
                {
                  name: describePort(chosen),
                  address: 'serial:0',
                  bonded: true,
                },
              ],
            });
          } catch (error) {
            fail(`未选择串口：${error?.name || ''} ${error?.message || error}`);
          }
          break;
        }

        case 'connect': {
          try {
            if (!port) {
              port = await navigator.serial.requestPort();
            }
            await port.open({ baudRate: SERIAL_BAUD, bufferSize: 4096 });
            writer = port.writable.getWriter();
            connected = true;
            keepReading = true;
            readLoop();
            push({ event: 'log', level: 'sys', text: `串口已打开，波特率 ${SERIAL_BAUD}` });
            reply({ label: describePort(port) });
          } catch (error) {
            fail(`打开串口失败：${error?.name || ''} ${error?.message || error}（检查是否被串口助手占用，或选了「传入」口）`);
          }
          break;
        }

        case 'disconnect':
          await closePort();
          reply({});
          break;

        case 'sendText': {
          const text = String(payload.text ?? '');
          if (!writer) {
            fail('串口未打开');
            break;
          }
          try {
            await writer.write(new TextEncoder().encode(text));
            reply({ bytes: text.length });
          } catch (error) {
            fail(`写入失败：${error?.message || error}`);
            break;
          }
          break;
        }

        case 'slam': {
          // 网页串口没有原生层，这里自己组帧、自己等 ack，语义与安卓端一致：
          //   App → 车  {"t":"slam","cmd":"start","id":7}
          //   车 → App  {"t":"ack","id":7,"ok":true,"msg":"..."} / {"t":"err","id":7,"msg":"..."}
          const cmd = String(payload.cmd ?? '');
          if (!['start', 'pause', 'resume', 'stop', 'save'].includes(cmd)) {
            fail('bad params: unknown slam cmd');
            break;
          }
          if (!writer) {
            fail('串口未打开');
            break;
          }
          const protocolId = slamSeq++;
          const frame = { t: 'slam', cmd };
          if (cmd === 'save' && payload.name) {
            frame.name = String(payload.name);
          }
          frame.id = protocolId;

          // 先挂等待、再写：车端回复可能比 write() 的 Promise 更早到。
          jsonSeen = 0;
          lastJsonLine = '';
          const waiting = new Promise((resolve, reject) => {
            const timer = setTimeout(() => {
              pendingSlam.delete(protocolId);
              reject(new Error(jsonSeen === 0
                ? `车端应答超时：2s 内没收到任何 JSON（id=${protocolId}），命令可能没到车端`
                : `车端应答超时：收到 ${jsonSeen} 条 JSON，但没有 id=${protocolId} 的应答，最后一条是 ${lastJsonLine.slice(0, 60)}`));
            }, ACK_TIMEOUT_MS);
            pendingSlam.set(protocolId, { resolve, reject, timer });
          });

          try {
            await writer.write(new TextEncoder().encode(`${JSON.stringify(frame)}\n`));
            const ack = await waiting;
            reply({ msg: ack.msg ?? 'ok', protocolId });
          } catch (error) {
            const waiter = pendingSlam.get(protocolId);
            if (waiter) {
              clearTimeout(waiter.timer);
              pendingSlam.delete(protocolId);
            }
            fail(error?.message || '建图命令失败');
          }
          break;
        }

        default:
          fail('unknown command');
      }
    },
  };
}

// ============================================================================
// 网页蓝牙（Web Bluetooth）：直接连 BLE 模块，浏览器里能扫出名字、点一下就连接
// ============================================================================

/**
 * 常见 BLE 串口透传服务。它们只是「可选服务白名单」——扫描时不过滤设备，
 * 否则杂牌模块永远出不来；连上之后再按这些 UUID 逐个探测特征。
 */
const BLE_SERVICES = [
  '6e400001-b5a3-f393-e0a9-e50e24dcca9e', // Nordic UART（nRF52 系列）
  '0000ffe0-0000-1000-8000-00805f9b34fb', // HM-10 / CC2541：FFE1 同特征双属性
  '0000fff0-0000-1000-8000-00805f9b34fb', // 杂牌（FFF1 通知 / FFF2 写）
  '0000ffe5-0000-1000-8000-00805f9b34fb', // 部分 JDY
  '49535343-fe7d-4ae5-8fa9-9fafd205e455', // Microchip 透传
];

/** ATT MTU 23 时的单包载荷上限。协商不到更大值就按这个切。 */
const BLE_CHUNK = 20;

function createBluetoothNative() {
  let device = null;
  let server = null;
  let writeChar = null;
  let notifyChar = null;
  let connected = false;
  /** 写入必须串行：BLE 栈不允许并发写同一个特征。 */
  let writeChain = Promise.resolve();
  let queuedBytes = 0;
  let droppedBytes = 0;

  let slamSeq = 1;
  const pendingSlam = new Map();
  let ackBuf = '';
  let jsonSeen = 0;
  let lastJsonLine = '';

  const push = (obj) => window[DISPATCH_NAME]?.(JSON.stringify(obj));
  const log = (text, level = 'sys') => push({ event: 'log', level, text });

  function bytesToText(bytes) {
    let out = '';
    for (let i = 0; i < bytes.length; i += 1) {
      out += String.fromCharCode(bytes[i]);
    }
    return out;
  }

  /** 在通知流里找 {"t":"ack"|"err","id":N}，语义与串口通道一致。 */
  function scanAck(text) {
    ackBuf += text;
    if (ackBuf.length > 4096) {
      ackBuf = ackBuf.slice(-2048);
    }
    const lines = ackBuf.split('\n');
    ackBuf = lines.pop() ?? '';
    for (const raw of lines) {
      const line = raw.replace(/\r/g, '').trim();
      if (!line.startsWith('{')) {
        continue;
      }
      jsonSeen += 1;
      lastJsonLine = line;
      let obj;
      try {
        obj = JSON.parse(line);
      } catch {
        continue;
      }
      const isAck = obj.t === 'ack' || obj.t === 'ok';
      const isErr = obj.t === 'err';
      if (!isAck && !isErr) {
        continue;
      }
      const waiter = pendingSlam.get(obj.id);
      if (!waiter) {
        log(`已忽略未匹配的应答（id=${obj.id}，t=${obj.t}），通常是对应请求已超时`);
        continue;
      }
      pendingSlam.delete(obj.id);
      clearTimeout(waiter.timer);
      if (isAck) {
        waiter.resolve(obj);
      } else {
        waiter.reject(new Error(obj.msg || '车端拒绝'));
      }
    }
  }

  function abortPendingSlam(reason) {
    for (const [id, waiter] of pendingSlam) {
      clearTimeout(waiter.timer);
      waiter.reject(new Error(reason));
      pendingSlam.delete(id);
    }
    ackBuf = '';
  }

  function onNotify(event) {
    const view = event.target.value;
    if (!view) {
      return;
    }
    const bytes = new Uint8Array(view.buffer, view.byteOffset, view.byteLength);
    const text = bytesToText(bytes);
    scanAck(text);
    push({ event: 'data', data: text });
  }

  /**
   * 在已发现的服务里挑出「能写」和「能通知」的特征。
   * 优先级：同一特征双属性（HM-10 的 FFE1）> 分别命中 > 同服务内兜底。
   */
  async function pickCharacteristics() {
    const services = await server.getPrimaryServices();
    let fallbackWrite = null;
    let fallbackNotify = null;
    const found = [];

    for (const svc of services) {
      let chars;
      try {
        chars = await svc.getCharacteristics();
      } catch {
        continue;
      }
      for (const ch of chars) {
        const p = ch.properties || {};
        const canWrite = p.write || p.writeWithoutResponse;
        const canNotify = p.notify || p.indicate;
        if (!canWrite && !canNotify) {
          continue;
        }
        found.push(`${svc.uuid.slice(4, 8)}/${ch.uuid.slice(4, 8)}${canWrite ? ' W' : ''}${canNotify ? ' N' : ''}`);
        if (canWrite && canNotify) {
          log(`发现串口特征（同特征双属性）：服务 ${svc.uuid.slice(4, 8)} 特征 ${ch.uuid.slice(4, 8)}`);
          return { write: ch, notify: ch };
        }
        if (canWrite && !fallbackWrite) {
          fallbackWrite = ch;
        }
        if (canNotify && !fallbackNotify) {
          fallbackNotify = ch;
        }
      }
    }

    log(`GATT 探测结果：${found.length ? found.join(' | ') : '没有任何可写或可通知的特征'}`);
    if (fallbackWrite && fallbackNotify) {
      log('使用「可写 + 可通知」组合（非同特征）');
      return { write: fallbackWrite, notify: fallbackNotify };
    }
    return null;
  }

  async function requestAnyDevice() {
    // acceptAllDevices：不在扫描阶段过滤，否则杂牌模块扫不出来。
    // optionalServices：不预先声明的话，连上后 getPrimaryServices() 会直接抛错。
    return navigator.bluetooth.requestDevice({
      acceptAllDevices: true,
      optionalServices: BLE_SERVICES,
    });
  }

  function enqueue(bytes) {
    // 背压：BLE 慢时不能让队列无限长。V/心跳丢了无所谓，下一帧 50ms 后就来。
    if (queuedBytes > 4096) {
      droppedBytes += bytes.length;
      return Promise.resolve();
    }
    queuedBytes += bytes.length;
    writeChain = writeChain
      .then(async () => {
        try {
          for (let i = 0; i < bytes.length; i += BLE_CHUNK) {
            const chunk = bytes.slice(i, i + BLE_CHUNK);
            const p = writeChar.properties || {};
            if (p.writeWithoutResponse && typeof writeChar.writeValueWithoutResponse === 'function') {
              await writeChar.writeValueWithoutResponse(chunk);
            } else {
              await writeChar.writeValue(chunk);
            }
          }
        } catch (error) {
          // 单次写失败不立刻判死：BLE 偶发 GATT_BUSY，下一帧继续写往往就好了。
          // 连续失败才由上层超时暴露出来。
          log(`BLE 写入失败：${error?.message || error}`, 'err');
        } finally {
          queuedBytes -= bytes.length;
        }
      })
      .catch(() => {});
    return writeChain;
  }

  function onGattDisconnected() {
    if (!connected) {
      return;
    }
    connected = false;
    abortPendingSlam('蓝牙链路已断开');
    push({ event: 'disconnect', error: 'BLE 链路已断开' });
  }

  async function teardown() {
    connected = false;
    abortPendingSlam('已断开');
    try {
      await notifyChar?.stopNotifications();
    } catch {
      /* 未订阅 */
    }
    if (notifyChar) {
      try {
        notifyChar.removeEventListener('characteristicvaluechanged', onNotify);
      } catch {
        /* 已移除 */
      }
    }
    try {
      server?.disconnect();
    } catch {
      /* 已断开 */
    }
    server = null;
    writeChar = null;
    notifyChar = null;
  }

  return {
    isMock: false,
    isBluetooth: true,

    async postMessage(raw) {
      let req;
      try {
        req = JSON.parse(raw);
      } catch {
        return;
      }
      const payload = req.payload ?? {};
      const reply = (result) => push({ id: req.id, ok: true, result });
      const fail = (error) => push({ id: req.id, ok: false, error });

      if (!('bluetooth' in navigator)) {
        fail('当前浏览器不支持 Web Bluetooth：请用 Chrome/Edge，并通过 http://localhost 打开');
        return;
      }

      switch (req.type) {
        case 'scan': {
          try {
            if (connected) {
              await teardown();
              push({ event: 'disconnect', error: '切换设备，已断开' });
            }
            log('正在扫描 BLE 设备…（选择框里按名字选你的模块）');
            device = await requestAnyDevice();
            const name = device.name || '未命名 BLE 设备';
            log(`已选中：${name}（${device.id}）`);
            reply({
              devices: [{ name, address: device.id, bonded: true }],
            });
          } catch (error) {
            fail(`未选择设备：${error?.name || ''} ${error?.message || error}`);
          }
          break;
        }

        case 'connect': {
          try {
            if (!device) {
              device = await requestAnyDevice();
            }
            if (device.gatt) {
              // 同一设备重复连接前先断开，否则 gatt.connect() 可能直接返回旧连接
              if (device.gatt.connected) {
                device.gatt.disconnect();
              }
            }
            server = await device.gatt.connect();
            const picked = await pickCharacteristics();
            if (!picked) {
              await teardown();
              fail('没找到串口特征：这个设备可能不是透传模块，或不在已知服务列表里');
              break;
            }
            writeChar = picked.write;
            notifyChar = picked.notify;
            if (typeof notifyChar.startNotifications === 'function') {
              await notifyChar.startNotifications();
              notifyChar.addEventListener('characteristicvaluechanged', onNotify);
            } else {
              throw new Error('该特征不支持通知，收不到车端数据');
            }
            device.addEventListener('gattserverdisconnected', onGattDisconnected);
            connected = true;
            log(`BLE 已连接：${device.name || device.id}`);
            reply({ label: device.name || device.id });
          } catch (error) {
            await teardown();
            fail(`BLE 连接失败：${error?.name || ''} ${error?.message || error}`);
          }
          break;
        }

        case 'disconnect':
          await teardown();
          reply({});
          break;

        case 'sendText': {
          const text = String(payload.text ?? '');
          if (!connected || !writeChar) {
            fail('BLE 未连接');
            break;
          }
          await enqueue(new TextEncoder().encode(text));
          if (droppedBytes > 0) {
            log(`BLE 发送拥塞，已丢弃 ${droppedBytes} 字节（运动帧可丢，下一帧会补）`, 'sys');
            droppedBytes = 0;
          }
          reply({ bytes: text.length });
          break;
        }

        case 'slam': {
          const cmd = String(payload.cmd ?? '');
          if (!['start', 'pause', 'resume', 'stop', 'save'].includes(cmd)) {
            fail('bad params: unknown slam cmd');
            break;
          }
          if (!connected) {
            fail('BLE 未连接');
            break;
          }
          const protocolId = slamSeq++;
          const frame = { t: 'slam', cmd };
          if (cmd === 'save' && payload.name) {
            frame.name = String(payload.name);
          }
          frame.id = protocolId;

          jsonSeen = 0;
          lastJsonLine = '';
          const waiting = new Promise((resolve, reject) => {
            const timer = setTimeout(() => {
              pendingSlam.delete(protocolId);
              reject(new Error(jsonSeen === 0
                ? `车端应答超时：2s 内没收到任何 JSON（id=${protocolId}），命令可能没到车端`
                : `车端应答超时：收到 ${jsonSeen} 条 JSON，但没有 id=${protocolId} 的应答，最后一条是 ${lastJsonLine.slice(0, 60)}`));
            }, ACK_TIMEOUT_MS);
            pendingSlam.set(protocolId, { resolve, reject, timer });
          });

          try {
            await enqueue(new TextEncoder().encode(`${JSON.stringify(frame)}\n`));
            const ack = await waiting;
            reply({ msg: ack.msg ?? 'ok', protocolId });
          } catch (error) {
            const waiter = pendingSlam.get(protocolId);
            if (waiter) {
              clearTimeout(waiter.timer);
              pendingSlam.delete(protocolId);
            }
            fail(error?.message || '建图命令失败');
          }
          break;
        }

        default:
          fail('unknown command');
      }
    },
  };
}

// ============================================================================
// 本机串口代理：由预览服务器代开 COM 口，网页就能「列出名字 → 点一下连接」
// ============================================================================

/**
 * 为什么需要它：浏览器只提供 Web Serial，而它给不出蓝牙串口的名字
 * （蓝牙虚拟口没有 USB VID/PID），每次还得在 Chrome 的选择框里盲选 COM 号。
 * 预览服务器是本地 Node 进程，可以直接枚举「COM14 = HC-04」并代为开闸放水，
 * 于是经典蓝牙也变成「扫描出名字 → 点选连接」，和手机 App 的体验一致。
 *
 * 协议：POST /api/serial/open {port, baud} → {id}
 *      GET  /api/serial/stream?id=…    → SSE，event: data/close/error
 *      POST /api/serial/write {id, base64}
 *      POST /api/serial/close {id}
 */
function createProxyNative() {
  let sessionId = null;
  let stream = null;
  let connected = false;
  let portName = '';

  // 附近经典蓝牙扫描（SSE）与会话状态
  let discovery = null;
  let scanDevices = [];

  function stopDiscovery() {
    if (discovery) {
      const es = discovery;
      discovery = null;
      try {
        es.close();
      } catch {
        /* 已关闭 */
      }
    }
  }

  function formatMac(mac) {
    const hex = String(mac || '').replace(/[^0-9A-Fa-f]/g, '').toUpperCase();
    if (hex.length !== 12) return hex || String(mac || '');
    return hex.match(/.{2}/g).join(':');
  }

  let slamSeq = 1;
  const pendingSlam = new Map();
  let ackBuf = '';
  let jsonSeen = 0;
  let lastJsonLine = '';

  const push = (obj) => window[DISPATCH_NAME]?.(JSON.stringify(obj));
  const log = (text, level = 'sys') => push({ event: 'log', level, text });

  async function api(path, body) {
    const res = await fetch(path, body
      ? { method: 'POST', headers: { 'Content-Type': 'application/json' }, body: JSON.stringify(body) }
      : { cache: 'no-store' });
    const data = await res.json().catch(() => ({}));
    if (!res.ok || data.ok === false) {
      throw new Error(data.error || `HTTP ${res.status}`);
    }
    return data;
  }

  function bytesToBase64(bytes) {
    let binary = '';
    for (let i = 0; i < bytes.length; i += 1) {
      binary += String.fromCharCode(bytes[i]);
    }
    return btoa(binary);
  }

  function base64ToText(b64) {
    const binary = atob(b64);
    let out = '';
    for (let i = 0; i < binary.length; i += 1) {
      out += String.fromCharCode(binary.charCodeAt(i) & 0xff);
    }
    return out;
  }

  function scanAck(text) {
    ackBuf += text;
    if (ackBuf.length > 4096) {
      ackBuf = ackBuf.slice(-2048);
    }
    const lines = ackBuf.split('\n');
    ackBuf = lines.pop() ?? '';
    for (const raw of lines) {
      const line = raw.replace(/\r/g, '').trim();
      if (!line.startsWith('{')) {
        continue;
      }
      jsonSeen += 1;
      lastJsonLine = line;
      let obj;
      try {
        obj = JSON.parse(line);
      } catch {
        continue;
      }
      const isAck = obj.t === 'ack' || obj.t === 'ok';
      const isErr = obj.t === 'err';
      if (!isAck && !isErr) {
        continue;
      }
      const waiter = pendingSlam.get(obj.id);
      if (!waiter) {
        log(`已忽略未匹配的应答（id=${obj.id}，t=${obj.t}），通常是对应请求已超时`);
        continue;
      }
      pendingSlam.delete(obj.id);
      clearTimeout(waiter.timer);
      if (isAck) {
        waiter.resolve(obj);
      } else {
        waiter.reject(new Error(obj.msg || '车端拒绝'));
      }
    }
  }

  function abortPendingSlam(reason) {
    for (const [id, waiter] of pendingSlam) {
      clearTimeout(waiter.timer);
      waiter.reject(new Error(reason));
      pendingSlam.delete(id);
    }
    ackBuf = '';
  }

  async function teardown() {
    connected = false;
    stopDiscovery();
    abortPendingSlam('已断开');
    const closing = sessionId;
    sessionId = null;
    try {
      stream?.close();
    } catch {
      /* 已关闭 */
    }
    stream = null;
    if (closing) {
      try {
        await api('/api/serial/close', { id: closing });
      } catch {
        /* 服务端已回收 */
      }
    }
  }

  // 扫描附近经典蓝牙设备：不阻塞「扫描」应答，设备到达就实时推给前端列表。
  function startNearbyScan(bondedSet) {
    let es;
    try {
      es = new EventSource('/api/bt/scan');
    } catch (error) {
      log(`附近蓝牙扫描不可用：${error?.message || error}`, 'err');
      emitDevices({ devices: scanDevices.slice(), scanning: false, added: 0 });
      return;
    }
    discovery = es;
    let added = 0;
    let reportedError = false;
    emitDevices({ devices: scanDevices.slice(), scanning: true, added: 0 });

    es.addEventListener('device', (event) => {
      if (discovery !== es) return;
      let d;
      try {
        d = JSON.parse(event.data);
      } catch {
        return;
      }
      const mac = String(d.mac || '').toUpperCase();
      if (!mac) return;
      const bonded = bondedSet.has(mac) || Boolean(d.paired);
      const incomingName = String(d.name || '').trim();
      const existing = scanDevices.find((x) => String(x.mac || '').toUpperCase() === mac);
      if (existing) {
        existing.bonded = existing.port ? true : bonded;
        if (!existing.id && d.id) existing.id = d.id;
        // 名字经常在 Added 之后才解析出来：收到后把占位名替换掉
        if (incomingName && (!existing.name || existing.name === '(未命名)')) {
          const wasUnnamed = !existing.name || existing.name === '(未命名)';
          existing.name = incomingName;
          if (wasUnnamed) {
            log(`附近设备 ${formatMac(mac)} 名称更新为：${incomingName}`);
          }
        }
      } else {
        scanDevices.push({
          name: incomingName || '(未命名)',
          address: formatMac(mac),
          port: '',
          mac,
          id: d.id || '',
          bonded,
          usable: true,
          near: true,
        });
        added += 1;
        log(`附近发现：${incomingName || '(未命名)'}（${formatMac(mac)}）${bonded ? '已配对' : '未配对'}`);
      }
      emitDevices({ devices: scanDevices.slice(), scanning: true, added });
    });

    es.addEventListener('scanerror', (event) => {
      if (discovery !== es) return;
      let message = String(event.data || '');
      try {
        message = JSON.parse(event.data).error || message;
      } catch {
        /* 原文 */
      }
      if (!reportedError) {
        reportedError = true;
        log(`附近蓝牙扫描失败：${message}`, 'err');
      }
    });

    es.addEventListener('done', () => {
      if (discovery !== es) return;
      stopDiscovery();
      log(`附近蓝牙扫描完成：新增 ${added} 个设备（共 ${scanDevices.length} 项）`);
      emitDevices({ devices: scanDevices.slice(), scanning: false, added });
    });

    es.addEventListener('error', () => {
      // 连接层错误：服务端关闭 SSE 时也会触发。稍后若仍未结束就收尾，避免按钮一直显示扫描中
      if (discovery !== es) return;
      setTimeout(() => {
        if (discovery !== es) return;
        stopDiscovery();
        emitDevices({ devices: scanDevices.slice(), scanning: false, added });
      }, 400);
    });
  }

  return {
    isMock: false,
    isProxy: true,

    async postMessage(raw) {
      let req;
      try {
        req = JSON.parse(raw);
      } catch {
        return;
      }
      const payload = req.payload ?? {};
      const reply = (result) => push({ id: req.id, ok: true, result });
      const fail = (error) => push({ id: req.id, ok: false, error });

      switch (req.type) {
        case 'scan': {
          try {
            stopDiscovery();
            if (connected) {
              await teardown();
              push({ event: 'disconnect', error: '切换设备，已断开' });
            }
            const data = await api('/api/ports');
            const bondedSet = new Set(
              (data.bondedMacs || []).map((m) => String(m).toUpperCase()),
            );
            scanDevices = (data.ports || []).map((p) => ({
              name: p.name,
              address: p.port,
              port: p.port,
              mac: p.mac || '',
              bonded: true,
              // usable=false 的占位口点连接一定失败，前端可以置灰
              usable: p.usable !== false,
              near: false,
            }));
            log(`扫描到 ${scanDevices.length} 个串口：${scanDevices.map((d) => `${d.name}(${d.address})`).join('、')}`);
            // 先立刻返回已配对串口，附近设备由 startNearbyScan 陆续推送
            reply({ devices: scanDevices.slice() });
            startNearbyScan(bondedSet);
          } catch (error) {
            fail(`枚举串口失败：${error?.message || error}`);
          }
          break;
        }

        case 'connect': {
          const dev = payload.device || {};
          let target = String(
            dev.port ||
              payload.address ||
              (dev.address && /^COM\d+$/i.test(dev.address) ? dev.address : '') ||
              portName ||
              '',
          );
          stopDiscovery();

          // 附近扫描到的未配对设备：先配对（默认 PIN 1234），等 Windows 建出 SPP 串口
          if (!target) {
            if (!dev.id) {
              fail('该设备没有可用的串口');
              break;
            }
            log(`正在与 ${dev.name || dev.address || dev.mac} 配对（PIN 1234）…`);
            try {
              const paired = await api('/api/bt/pair', {
                mac: dev.mac || '',
                id: dev.id,
                pin: '1234',
              });
              target = String(paired.port || '');
              if (!target) {
                fail(paired.error || '配对成功，但系统尚未生成串口');
                break;
              }
              log(`配对成功：${dev.name || dev.address} → ${target}`);
            } catch (error) {
              fail(`配对失败：${error?.message || error}`);
              break;
            }
          }
          if (!target) {
            fail('未指定串口');
            break;
          }
          try {
            const info = await api('/api/serial/open', { port: target, baud: SERIAL_BAUD });
            sessionId = info.id;
            portName = target;
            jsonSeen = 0;
            lastJsonLine = '';

            stream = new EventSource(`/api/serial/stream?id=${encodeURIComponent(sessionId)}`);
            stream.addEventListener('data', (event) => {
              let b64;
              try {
                b64 = JSON.parse(event.data);
              } catch {
                return;
              }
              const text = base64ToText(b64);
              scanAck(text);
              push({ event: 'data', data: text });
            });
            stream.addEventListener('close', (event) => {
              if (!connected) {
                return;
              }
              connected = false;
              abortPendingSlam('串口已关闭');
              push({ event: 'disconnect', error: String(event.data || '串口已关闭').replace(/"/g, '') });
            });
            stream.addEventListener('error', (event) => {
              // SSE 自带重连；会话没了会一直 404，这里只在有数据时提示
              if (event.data) {
                log(`串口错误：${String(event.data).replace(/"/g, '')}`, 'err');
              }
            });
            connected = true;
            log(`串口已打开：${target}，波特率 ${SERIAL_BAUD}（本机代理）`);
            reply({ label: target });
          } catch (error) {
            await teardown();
            fail(`打开串口失败：${error?.message || error}（检查是否被串口助手占用）`);
          }
          break;
        }

        case 'disconnect':
          await teardown();
          reply({});
          break;

        case 'sendText': {
          const text = String(payload.text ?? '');
          if (!connected || !sessionId) {
            fail('串口未打开');
            break;
          }
          try {
            await api('/api/serial/write', {
              id: sessionId,
              base64: bytesToBase64(new TextEncoder().encode(text)),
            });
            reply({ bytes: text.length });
          } catch (error) {
            fail(`写入失败：${error?.message || error}`);
          }
          break;
        }

        case 'slam': {
          const cmd = String(payload.cmd ?? '');
          if (!['start', 'pause', 'resume', 'stop', 'save'].includes(cmd)) {
            fail('bad params: unknown slam cmd');
            break;
          }
          if (!connected) {
            fail('串口未打开');
            break;
          }
          const protocolId = slamSeq++;
          const frame = { t: 'slam', cmd };
          if (cmd === 'save' && payload.name) {
            frame.name = String(payload.name);
          }
          frame.id = protocolId;

          jsonSeen = 0;
          lastJsonLine = '';
          const waiting = new Promise((resolve, reject) => {
            const timer = setTimeout(() => {
              pendingSlam.delete(protocolId);
              reject(new Error(jsonSeen === 0
                ? `车端应答超时：2s 内没收到任何 JSON（id=${protocolId}），命令可能没到车端`
                : `车端应答超时：收到 ${jsonSeen} 条 JSON，但没有 id=${protocolId} 的应答，最后一条是 ${lastJsonLine.slice(0, 60)}`));
            }, ACK_TIMEOUT_MS);
            pendingSlam.set(protocolId, { resolve, reject, timer });
          });

          try {
            await api('/api/serial/write', {
              id: sessionId,
              base64: bytesToBase64(new TextEncoder().encode(`${JSON.stringify(frame)}\n`)),
            });
            const ack = await waiting;
            reply({ msg: ack.msg ?? 'ok', protocolId });
          } catch (error) {
            const waiter = pendingSlam.get(protocolId);
            if (waiter) {
              clearTimeout(waiter.timer);
              pendingSlam.delete(protocolId);
            }
            fail(error?.message || '建图命令失败');
          }
          break;
        }

        default:
          fail('unknown command');
      }
    },
  };
}

// ============================================================================
// 浏览器调试用的模拟原生层
// ============================================================================
function mockChecksum(body) {
  let sum = 0;
  for (let i = 0; i < body.length; i += 1) {
    sum += body.charCodeAt(i);
  }
  return (sum & 0xff).toString(16).toUpperCase().padStart(2, '0');
}

function mockSigned(value, digits) {
  const clamped = Math.max(-(10 ** digits - 1), Math.min(10 ** digits - 1, Math.round(value)));
  return (clamped < 0 ? '-' : '+') + String(Math.abs(clamped)).padStart(digits, '0');
}

/** 按协议 v2 造 T 帧（实测速度 + 状态位），保证前端解析路径与真机一致。 */
function mockMotionFrame(v, w, flags) {
  const body = `T,${mockSigned(v, 3)},${mockSigned(w, 3)},${(flags & 0x0f).toString(16).toUpperCase()}`;
  return `${body}*${mockChecksum(body)}\n`;
}

/** 按协议 v2 造 S 帧（电池 / 建图 / 点数）。 */
function mockStatusFrame(batt, slam, pts) {
  const body = `S,${String(batt).padStart(3, '0')},${slam},${String(pts).padStart(5, '0')}`;
  return `${body}*${mockChecksum(body)}\n`;
}

function createMockNative() {
  const devices = [
    { name: 'HC-04', address: '00:1A:7D:DA:71:04', bonded: true },
    { name: 'HC-05', address: '00:1A:7D:DA:71:05', bonded: true },
    { name: 'ESP32-SLAM', address: '24:6F:28:AA:BB:01', bonded: false },
  ];

  let connected = false;
  let rxTimer = null;
  let slamState = 0;
  let slamPoints = 0;
  let seq = 0;
  // 模拟「实测速度」：跟着收到的 V 帧走，这样「实测」小字才有东西可看
  let simV = 0;
  let simW = 0;
  let simTick = 0;
  let simFailsafeUntil = 0;

  const push = (obj) => {
    setTimeout(() => window[DISPATCH_NAME]?.(JSON.stringify(obj)), 0);
  };

  const startSimulation = () => {
    stopSimulation();
    // T 帧 10Hz、S 帧 1Hz：和真机节奏一致，才能验证「实测 vs 指令」的显示
    simTick = 0;
    rxTimer = setInterval(() => {
      if (slamState === 1) {
        slamPoints += Math.round(Math.random() * 12);
      }
      const failsafe = Date.now() < simFailsafeUntil ? 2 : 0;
      const flags = (connected ? 1 : 0) | failsafe | 4;
      push({ event: 'data', data: mockMotionFrame(simV, simW, flags) });
      simTick += 1;
      if (simTick % 10 === 0) {
        push({
          event: 'data',
          data: mockStatusFrame(118 - (slamPoints % 7), slamState, slamPoints),
        });
      }
    }, 100);
  };

  const stopSimulation = () => {
    if (rxTimer) {
      clearInterval(rxTimer);
      rxTimer = null;
    }
  };

  return {
    isMock: true,
    postMessage(raw) {
      let req;
      try {
        req = JSON.parse(raw);
      } catch {
        return;
      }
      const reply = (result) => push({ id: req.id, ok: true, result });
      const fail = (error) => push({ id: req.id, ok: false, error });

      switch (req.type) {
        case 'scan':
          setTimeout(() => reply({ devices }), 400);
          break;

        case 'connect':
          setTimeout(() => {
            connected = true;
            startSimulation();
            reply({ label: req.payload?.device?.name ?? '模拟设备' });
          }, 300);
          break;

        case 'disconnect':
          stopSimulation();
          connected = false;
          reply({});
          break;

        case 'sendText': {
          const text = String(req.payload?.text ?? '');
          // 摇杆的 V 帧直接当成"实测"回灌，模拟闭环跟随
          const motion = text.match(/^V,([+-]\d{3}),([+-]\d{3}),\d{4}/m);
          if (motion) {
            simV = Number(motion[1]);
            simW = Number(motion[2]);
          }
          if (text.startsWith('X')) {
            simV = 0;
            simW = 0;
            simFailsafeUntil = Date.now() + 400;
          }
          if (text.startsWith('H')) {
            seq += 1;
          }
          reply({ bytes: text.length });
          break;
        }

        case 'slam': {
          const cmd = req.payload?.cmd;
          if (cmd === 'start') {
            if (slamState !== 2 && slamState !== 1) {
              slamPoints = 0;
            }
            slamState = 1;
          } else if (cmd === 'pause') {
            slamState = 2;
          } else if (cmd === 'resume') {
            slamState = 1;
          } else if (cmd === 'stop') {
            slamState = 0;
          } else if (cmd === 'save') {
            if (slamState === 0) {
              fail('slam not running');
              return;
            }
            slamState = 3;
          }
          reply({ ok: true });
          break;
        }

        default:
          fail('unknown command');
      }
    },
  };
}
