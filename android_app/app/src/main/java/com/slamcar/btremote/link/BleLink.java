package com.slamcar.btremote.link;

import android.Manifest;
import android.bluetooth.BluetoothAdapter;
import android.bluetooth.BluetoothDevice;
import android.bluetooth.BluetoothGatt;
import android.bluetooth.BluetoothGattCallback;
import android.bluetooth.BluetoothGattCharacteristic;
import android.bluetooth.BluetoothGattDescriptor;
import android.bluetooth.BluetoothGattService;
import android.bluetooth.BluetoothProfile;
import android.bluetooth.le.BluetoothLeScanner;
import android.bluetooth.le.ScanCallback;
import android.bluetooth.le.ScanResult;
import android.bluetooth.le.ScanSettings;
import android.content.Context;
import android.content.pm.PackageManager;
import android.os.Build;
import android.os.Handler;
import android.os.Looper;

import java.util.ArrayDeque;
import java.util.ArrayList;
import java.util.LinkedHashMap;
import java.util.List;
import java.util.Map;
import java.util.UUID;
import java.util.concurrent.CountDownLatch;
import java.util.concurrent.TimeUnit;
import java.util.concurrent.atomic.AtomicBoolean;

/**
 * BLE 链路（GATT）。
 *
 * 与 SPP 最大的不同：连接是异步的，而且 GATT 操作必须串行——同一时刻只能有一个
 * requestMtu / discoverServices / writeCharacteristic 在途。所以这里：
 *   - 所有 GATT 操作都 post 到主线程 Handler，天然串行；
 *   - connect() 用 CountDownLatch 把异步流程「同步化」，超时 15s；
 *   - 写用队列 + onCharacteristicWrite 回调驱动下一片，绝不并发写。
 *
 * 分片规则见 WriteChunker：只有最后一片带 \n。
 */
public final class BleLink implements Link {

    private static final UUID CCCD = UUID.fromString("00002902-0000-1000-8000-00805f9b34fb");

    private static final long CONNECT_TIMEOUT_MS = 15_000L;
    private static final long DISCOVER_TIMEOUT_MS = 12_000L;
    private static final long WRITE_TIMEOUT_MS = 3_000L;

    /** 协议按 MTU 23 预算，主动要 247 是为了减少分片；模块不支持时以回调值为准。 */
    private static final int REQUESTED_MTU = 247;

    private final Context context;
    private final Handler handler = new Handler(Looper.getMainLooper());

    private final Object scanLock = new Object();
    private final List<DeviceInfo> scanResults = new ArrayList<>();
    private final Map<String, String> seen = new LinkedHashMap<>();
    private boolean scanning;
    private Link.ScanCallback pendingScan;

    private final Object writeLock = new Object();
    private final ArrayDeque<byte[]> writeQueue = new ArrayDeque<>();

    private final AtomicBoolean disconnectNotified = new AtomicBoolean(false);

    private volatile BluetoothGatt gatt;
    private volatile BluetoothGattCharacteristic writeChar;
    private volatile BluetoothGattCharacteristic notifyChar;
    private volatile GattProfile profile;
    private volatile int mtu = WriteChunker.DEFAULT_MTU;
    private volatile boolean connected;
    private volatile boolean writing;

    private volatile CountDownLatch connectLatch;
    private volatile String connectError;
    private volatile Callback callback;

    private final Runnable writeTimeout = () -> {
        if (writing) {
            writing = false;
            onLinkLost("写入超时（" + (WRITE_TIMEOUT_MS / 1000) + "s 无写入回调）");
        }
    };

    public BleLink(Context context) {
        this.context = context.getApplicationContext();
    }

    @Override
    public String mode() {
        return MODE_BLE;
    }

    @Override
    public boolean isConnected() {
        return connected;
    }

    // ========================================================================
    // 扫描
    // ========================================================================

    @Override
    public void scan(Link.ScanCallback callback) throws LinkException {
        ensurePermission(Manifest.permission.BLUETOOTH_SCAN, "蓝牙扫描权限");
        BluetoothAdapter adapter = adapterOrThrow();
        if (!adapter.isEnabled()) {
            throw new LinkException("蓝牙未开启，请先在系统设置中打开");
        }
        BluetoothLeScanner scanner = adapter.getBluetoothLeScanner();
        if (scanner == null) {
            throw new LinkException("BLE 扫描不可用（设备不支持或系统关闭了扫描）");
        }

        synchronized (scanLock) {
            if (scanning) {
                throw new LinkException("正在扫描中，请稍候");
            }
            scanning = true;
            scanResults.clear();
            seen.clear();
            pendingScan = callback;
        }

        handler.post(() -> {
            try {
                ScanSettings settings = new ScanSettings.Builder()
                        .setScanMode(ScanSettings.SCAN_MODE_LOW_LATENCY)
                        .build();
                scanner.startScan(null, settings, scanCallback);
            } catch (SecurityException e) {
                finishScan(null, "缺少蓝牙扫描权限");
            } catch (RuntimeException e) {
                finishScan(null, "启动扫描失败：" + e.getMessage());
            }
        });
        // 8s 主动收口：BLE 广播是持续的，不设上限会一直扫下去
        handler.postDelayed(this::stopScanAndDeliver, 8000L);
    }

    private final android.bluetooth.le.ScanCallback scanCallback =
            new android.bluetooth.le.ScanCallback() {
        @Override
        public void onScanResult(int callbackType, ScanResult result) {
            BluetoothDevice device = result.getDevice();
            if (device == null) {
                return;
            }
            String address = device.getAddress();
            String name = null;
            try {
                name = device.getName();
            } catch (SecurityException ignored) {
                // 没连接权限时读不到名字，退回广播里的名字
            }
            if (name == null || name.isEmpty()) {
                if (result.getScanRecord() != null) {
                    name = result.getScanRecord().getDeviceName();
                }
            }
            boolean bonded = false;
            try {
                bonded = device.getBondState() == BluetoothDevice.BOND_BONDED;
            } catch (SecurityException ignored) {
            }

            synchronized (scanLock) {
                if (!scanning || seen.containsKey(address)) {
                    return;
                }
                seen.put(address, name == null ? "" : name);
                scanResults.add(new DeviceInfo(name == null ? "" : name, address, bonded));
            }
        }

        @Override
        public void onBatchScanResults(List<ScanResult> results) {
            if (results == null) {
                return;
            }
            for (ScanResult result : results) {
                onScanResult(ScanSettings.CALLBACK_TYPE_ALL_MATCHES, result);
            }
        }

        @Override
        public void onScanFailed(int errorCode) {
            finishScan(null, "BLE 扫描失败，错误码 " + errorCode);
        }
    };

    private void stopScanAndDeliver() {
        BluetoothAdapter adapter = BluetoothAdapter.getDefaultAdapter();
        if (adapter != null) {
            BluetoothLeScanner scanner = adapter.getBluetoothLeScanner();
            if (scanner != null) {
                try {
                    scanner.stopScan(scanCallback);
                } catch (RuntimeException ignored) {
                    // 扫描已停止或权限被撤销
                }
            }
        }
        finishScan(snapshotScanResults(), null);
    }

    private List<DeviceInfo> snapshotScanResults() {
        synchronized (scanLock) {
            return new ArrayList<>(scanResults);
        }
    }

    private void finishScan(List<DeviceInfo> devices, String error) {
        Link.ScanCallback cb;
        synchronized (scanLock) {
            if (!scanning && pendingScan == null) {
                return;
            }
            scanning = false;
            cb = pendingScan;
            pendingScan = null;
        }
        if (cb == null) {
            return;
        }
        if (error != null) {
            cb.onError(error);
        } else {
            cb.onResult(devices == null ? new ArrayList<DeviceInfo>() : devices);
        }
    }

    // ========================================================================
    // 连接
    // ========================================================================

    @Override
    public void connect(DeviceInfo device, Callback callback) throws LinkException {
        if (device == null || device.address.isEmpty()) {
            throw new LinkException("未选择设备");
        }
        ensurePermission(Manifest.permission.BLUETOOTH_CONNECT, "蓝牙连接权限");
        BluetoothAdapter adapter = adapterOrThrow();
        if (!adapter.isEnabled()) {
            throw new LinkException("蓝牙未开启，请先在系统设置中打开");
        }

        disconnect();

        BluetoothDevice remote;
        try {
            remote = adapter.getRemoteDevice(device.address);
        } catch (IllegalArgumentException e) {
            throw new LinkException("设备地址无效：" + device.address);
        }

        this.callback = callback;
        this.connectError = null;
        this.mtu = WriteChunker.DEFAULT_MTU;
        this.disconnectNotified.set(false);
        CountDownLatch latch = new CountDownLatch(1);
        this.connectLatch = latch;

        handler.post(() -> {
            try {
                gatt = remote.connectGatt(context, false, gattCallback, BluetoothDevice.TRANSPORT_LE);
                if (gatt == null) {
                    failConnect("无法创建 GATT 连接");
                }
            } catch (SecurityException e) {
                failConnect("缺少蓝牙连接权限");
            } catch (RuntimeException e) {
                failConnect("连接失败：" + e.getMessage());
            }
        });

        try {
            if (!latch.await(CONNECT_TIMEOUT_MS, TimeUnit.MILLISECONDS)) {
                cleanupGatt();
                throw new LinkException("BLE 连接超时（" + (CONNECT_TIMEOUT_MS / 1000) + "s）");
            }
        } catch (InterruptedException e) {
            Thread.currentThread().interrupt();
            cleanupGatt();
            throw new LinkException("连接被中断", e);
        }

        if (connectError != null) {
            throw new LinkException(connectError);
        }
        if (!connected) {
            throw new LinkException("BLE 连接未就绪");
        }
    }

    private final BluetoothGattCallback gattCallback = new BluetoothGattCallback() {

        @Override
        public void onConnectionStateChange(BluetoothGatt g, int status, int newState) {
            if (g != gatt) {
                return;
            }
            if (newState == BluetoothProfile.STATE_CONNECTED && status == BluetoothGatt.GATT_SUCCESS) {
                handler.post(() -> {
                    try {
                        // 先协商 MTU；即使失败，onMtuChanged 也会继续 discover
                        if (g == gatt && !g.requestMtu(REQUESTED_MTU)) {
                            g.discoverServices();
                        }
                    } catch (SecurityException e) {
                        failConnect("缺少蓝牙连接权限");
                    } catch (RuntimeException e) {
                        failConnect("初始化 GATT 失败：" + e.getMessage());
                    }
                });
                // 个别模块不回调 onMtuChanged，兜底 2s 后直接发现服务
                handler.postDelayed(() -> {
                    try {
                        if (g == gatt && gatt != null && profile == null) {
                            gatt.discoverServices();
                        }
                    } catch (RuntimeException ignored) {
                        // 已断链时会走到这里，由连接状态回调统一收口
                    }
                }, 2000L);
                return;
            }
            if (newState == BluetoothProfile.STATE_DISCONNECTED) {
                String reason = status == BluetoothGatt.GATT_SUCCESS
                        ? "设备已断开"
                        : "连接异常（GATT " + status + "）";
                if (connectLatch != null) {
                    failConnect(reason);
                } else {
                    onLinkLost(reason);
                }
            }
        }

        @Override
        public void onMtuChanged(BluetoothGatt g, int newMtu, int status) {
            if (g != gatt) {
                return;
            }
            if (status == BluetoothGatt.GATT_SUCCESS && newMtu > WriteChunker.DEFAULT_MTU) {
                mtu = newMtu;
                log("sys", "MTU 协商为 " + newMtu + "（单片载荷 " + WriteChunker.payloadSizeForMtu(newMtu) + " 字节）");
            } else {
                log("sys", "MTU 协商未生效，按默认 " + WriteChunker.DEFAULT_MTU + " 分片");
            }
            handler.post(() -> {
                try {
                    g.discoverServices();
                } catch (RuntimeException e) {
                    failConnect("服务发现失败：" + e.getMessage());
                }
            });
        }

        @Override
        public void onServicesDiscovered(BluetoothGatt g, int status) {
            if (g != gatt) {
                return;
            }
            if (status != BluetoothGatt.GATT_SUCCESS) {
                failConnect("服务发现失败（GATT " + status + "）");
                return;
            }

            GattProfile detected = GattProfile.detect(describeServices(g.getServices()));
            if (detected == null) {
                // 真机排查的关键：把发现到的服务和特征属性全量打出来
                log("err", "未找到可用串口特征，已发现 " + g.getServices().size()
                        + " 个服务：" + describeForLog(g.getServices()));
                failConnect("未找到可用的 BLE 串口特征（写 + 通知）");
                return;
            }
            profile = detected;
            log("sys", "发现 " + g.getServices().size() + " 个服务，匹配到 " + detected.name
                    + "（写 " + shortUuid(detected.writeCharUuid) + " / 通知 " + shortUuid(detected.notifyCharUuid) + "）");
            writeChar = findCharacteristic(g, detected.serviceUuid, detected.writeCharUuid);
            notifyChar = findCharacteristic(g, detected.serviceUuid, detected.notifyCharUuid);
            if (writeChar == null || notifyChar == null) {
                failConnect("特征已发现但取不到句柄，请重连");
                return;
            }

            handler.post(() -> {
                try {
                    if (!g.setCharacteristicNotification(notifyChar, true)) {
                        failConnect("订阅通知失败");
                        return;
                    }
                    BluetoothGattDescriptor descriptor = notifyChar.getDescriptor(CCCD);
                    if (descriptor == null) {
                        // 少数模块不需要写 CCCD，setCharacteristicNotification 已生效
                        completeConnect();
                        return;
                    }
                    descriptor.setValue(BluetoothGattDescriptor.ENABLE_NOTIFICATION_VALUE);
                    if (!g.writeDescriptor(descriptor)) {
                        failConnect("写入 CCCD 失败");
                    }
                } catch (SecurityException e) {
                    failConnect("缺少蓝牙连接权限");
                } catch (RuntimeException e) {
                    failConnect("订阅通知异常：" + e.getMessage());
                }
            });
            // 通知订阅迟迟不回调时兜底
            handler.postDelayed(() -> {
                if (g == gatt && connectLatch != null) {
                    completeConnect();
                }
            }, DISCOVER_TIMEOUT_MS);
        }

        @Override
        public void onDescriptorWrite(BluetoothGatt g, BluetoothGattDescriptor descriptor, int status) {
            if (g != gatt) {
                return;
            }
            if (status != BluetoothGatt.GATT_SUCCESS) {
                failConnect("订阅通知失败（GATT " + status + "）");
                return;
            }
            completeConnect();
        }

        @Override
        public void onCharacteristicWrite(BluetoothGatt g, BluetoothGattCharacteristic characteristic, int status) {
            if (g != gatt) {
                return;
            }
            handler.removeCallbacks(writeTimeout);
            writing = false;
            if (status != BluetoothGatt.GATT_SUCCESS) {
                onLinkLost("写入失败（GATT " + status + "）");
                return;
            }
            writeNext();
        }

        @Override
        public void onCharacteristicChanged(BluetoothGatt g, BluetoothGattCharacteristic characteristic) {
            if (g != gatt) {
                return;
            }
            handleNotify(characteristic.getValue());
        }

        @Override
        public void onCharacteristicChanged(BluetoothGatt g, BluetoothGattCharacteristic characteristic, byte[] value) {
            if (g != gatt) {
                return;
            }
            handleNotify(value);
        }
    };

    private void handleNotify(byte[] value) {
        if (value == null || value.length == 0) {
            return;
        }
        Callback cb = callback;
        if (cb != null) {
            cb.onData(value);
        }
    }

    private void completeConnect() {
        if (connected) {
            return;
        }
        log("sys", "BLE 链路就绪（" + (profile == null ? "未知 profile" : profile.name) + "）");
        connected = true;
        CountDownLatch latch = connectLatch;
        connectLatch = null;
        if (latch != null) {
            latch.countDown();
        }
        writeNext();
    }

    private void failConnect(String message) {
        connectError = message;
        callback = null;
        CountDownLatch latch = connectLatch;
        connectLatch = null;
        if (latch != null) {
            latch.countDown();
        }
        cleanupGatt();
    }

    // ========================================================================
    // 发送
    // ========================================================================

    @Override
    public void send(String line) throws LinkException {
        if (!connected) {
            throw new LinkException("链路未连接");
        }
        List<byte[]> chunks = WriteChunker.chunk(line, mtu);
        if (chunks.isEmpty()) {
            throw new LinkException("帧为空或超过 512 字节");
        }
        synchronized (writeLock) {
            writeQueue.addAll(chunks);
        }
        writeNext();
    }

    private void writeNext() {
        handler.post(() -> {
            if (!connected || writing) {
                return;
            }
            byte[] chunk;
            synchronized (writeLock) {
                chunk = writeQueue.poll();
            }
            if (chunk == null) {
                return;
            }
            BluetoothGatt g = gatt;
            BluetoothGattCharacteristic c = writeChar;
            if (g == null || c == null) {
                onLinkLost("写特征已失效，请重连");
                return;
            }

            writing = true;
            try {
                c.setWriteType(writeTypeFor(c));
                c.setValue(chunk);
                handler.removeCallbacks(writeTimeout);
                handler.postDelayed(writeTimeout, WRITE_TIMEOUT_MS);
                if (!g.writeCharacteristic(c)) {
                    handler.removeCallbacks(writeTimeout);
                    writing = false;
                    onLinkLost("系统拒绝了写入请求，请重连");
                }
            } catch (SecurityException e) {
                handler.removeCallbacks(writeTimeout);
                writing = false;
                onLinkLost("缺少蓝牙连接权限");
            } catch (RuntimeException e) {
                handler.removeCallbacks(writeTimeout);
                writing = false;
                onLinkLost("写入异常：" + e.getMessage());
            }
        });
    }

    private static int writeTypeFor(BluetoothGattCharacteristic characteristic) {
        int properties = characteristic.getProperties();
        if ((properties & BluetoothGattCharacteristic.PROPERTY_WRITE_NO_RESPONSE) != 0) {
            return BluetoothGattCharacteristic.WRITE_TYPE_NO_RESPONSE;
        }
        return BluetoothGattCharacteristic.WRITE_TYPE_DEFAULT;
    }

    // ========================================================================
    // 断开 / 清理
    // ========================================================================

    @Override
    public void disconnect() {
        connected = false;
        disconnectNotified.set(true);
        handler.removeCallbacks(writeTimeout);

        synchronized (writeLock) {
            writeQueue.clear();
        }
        writing = false;
        writeChar = null;
        notifyChar = null;
        profile = null;
        callback = null;

        CountDownLatch latch = connectLatch;
        connectLatch = null;
        if (latch != null) {
            connectError = "连接已取消";
            latch.countDown();
        }
        cleanupGatt();
    }

    private void onLinkLost(String reason) {
        if (!disconnectNotified.compareAndSet(false, true)) {
            return;
        }
        log("err", "BLE 断链：" + reason);
        connected = false;
        handler.removeCallbacks(writeTimeout);
        synchronized (writeLock) {
            writeQueue.clear();
        }
        writing = false;
        cleanupGatt();

        Callback cb = callback;
        callback = null;
        if (cb != null) {
            cb.onDisconnected(reason);
        }
    }

    private void cleanupGatt() {
        BluetoothGatt g = gatt;
        gatt = null;
        if (g == null) {
            return;
        }
        try {
            g.disconnect();
        } catch (RuntimeException ignored) {
            // 已断开时 disconnect 可能抛状态异常
        }
        try {
            g.close();
        } catch (RuntimeException ignored) {
        }
    }

    // ========================================================================
    // 服务/特征映射
    // ========================================================================

    private static List<GattProfile.Service> describeServices(List<BluetoothGattService> services) {
        List<GattProfile.Service> result = new ArrayList<>();
        if (services == null) {
            return result;
        }
        for (BluetoothGattService service : services) {
            List<GattProfile.Characteristic> characteristics = new ArrayList<>();
            for (BluetoothGattCharacteristic c : service.getCharacteristics()) {
                int properties = c.getProperties();
                boolean writable = (properties & (BluetoothGattCharacteristic.PROPERTY_WRITE
                        | BluetoothGattCharacteristic.PROPERTY_WRITE_NO_RESPONSE)) != 0;
                boolean notifiable = (properties & (BluetoothGattCharacteristic.PROPERTY_NOTIFY
                        | BluetoothGattCharacteristic.PROPERTY_INDICATE)) != 0;
                characteristics.add(new GattProfile.Characteristic(
                        c.getUuid().toString(), writable, notifiable));
            }
            result.add(new GattProfile.Service(service.getUuid().toString(), characteristics));
        }
        return result;
    }

    private static BluetoothGattCharacteristic findCharacteristic(
            BluetoothGatt g, String serviceUuid, String charUuid) {
        for (BluetoothGattService service : g.getServices()) {
            if (!service.getUuid().toString().equalsIgnoreCase(serviceUuid)) {
                continue;
            }
            for (BluetoothGattCharacteristic c : service.getCharacteristics()) {
                if (c.getUuid().toString().equalsIgnoreCase(charUuid)) {
                    return c;
                }
            }
        }
        return null;
    }

    private void log(String level, String text) {
        Callback cb = callback;
        if (cb != null) {
            cb.onLog(level, text);
        }
    }

    private static String shortUuid(String uuid) {
        if (uuid == null || uuid.isEmpty()) {
            return "?";
        }
        return uuid.length() >= 8 ? uuid.substring(4, 8) : uuid;
    }

    /** 特征探测失败时把「到底发现了什么」压成一行，最多列 12 个特征。 */
    private static String describeForLog(List<BluetoothGattService> services) {
        if (services == null || services.isEmpty()) {
            return "（无）";
        }
        StringBuilder sb = new StringBuilder();
        int chars = 0;
        outer:
        for (BluetoothGattService service : services) {
            sb.append(shortUuid(service.getUuid().toString())).append(":");
            for (BluetoothGattCharacteristic c : service.getCharacteristics()) {
                int p = c.getProperties();
                boolean writable = (p & (BluetoothGattCharacteristic.PROPERTY_WRITE
                        | BluetoothGattCharacteristic.PROPERTY_WRITE_NO_RESPONSE)) != 0;
                boolean notifiable = (p & (BluetoothGattCharacteristic.PROPERTY_NOTIFY
                        | BluetoothGattCharacteristic.PROPERTY_INDICATE)) != 0;
                sb.append(shortUuid(c.getUuid().toString()))
                        .append('[').append(writable ? 'W' : '-').append(notifiable ? 'N' : '-').append("] ");
                if (++chars >= 12) {
                    sb.append("…");
                    break outer;
                }
            }
            sb.append("| ");
        }
        return sb.toString();
    }

    private static BluetoothAdapter adapterOrThrow() throws LinkException {
        BluetoothAdapter adapter = BluetoothAdapter.getDefaultAdapter();
        if (adapter == null) {
            throw new LinkException("本机不支持蓝牙");
        }
        return adapter;
    }

    private void ensurePermission(String permission, String label) throws LinkException {
        if (Build.VERSION.SDK_INT >= Build.VERSION_CODES.S
                && context.checkSelfPermission(permission) != PackageManager.PERMISSION_GRANTED) {
            throw new LinkException("缺少" + label + "，请在系统设置中授予");
        }
    }
}
