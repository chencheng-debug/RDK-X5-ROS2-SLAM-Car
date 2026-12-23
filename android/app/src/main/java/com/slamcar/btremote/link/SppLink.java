package com.slamcar.btremote.link;

import android.Manifest;
import android.bluetooth.BluetoothAdapter;
import android.bluetooth.BluetoothDevice;
import android.bluetooth.BluetoothSocket;
import android.content.Context;
import android.content.pm.PackageManager;
import android.os.Build;

import java.io.IOException;
import java.io.InputStream;
import java.io.OutputStream;
import java.lang.reflect.Method;
import java.nio.charset.StandardCharsets;
import java.util.ArrayList;
import java.util.List;
import java.util.Set;
import java.util.UUID;
import java.util.concurrent.ExecutionException;
import java.util.concurrent.ExecutorService;
import java.util.concurrent.Executors;
import java.util.concurrent.Future;
import java.util.concurrent.TimeUnit;
import java.util.concurrent.TimeoutException;
import java.util.concurrent.atomic.AtomicBoolean;

/**
 * 经典蓝牙 SPP（RFCOMM）实现，对应车端 HC-04 / HC-05 / HC-06。
 *
 * 三个刻意的取舍：
 *   1. 扫描只列「已配对」设备。SPP 必须先配对，主动 discovery 既慢（约 12s）
 *      又不稳定，Android 12+ 还要额外权限，对固定一台车的场景没有收益。
 *   2. connect 自己加 10s 超时。BluetoothSocket.connect() 自身超时约 12s，
 *      不加超时前端会长时间卡在「连接中」。
 *   3. 主动 disconnect 时先置 connected=false 再关 socket。否则读线程被
 *      close 唤醒后抛的 IOException 会被误报成「对端断开」，前端会多弹一次错误。
 */
public final class SppLink implements Link {

    private static final UUID SPP_UUID =
            UUID.fromString("00001101-0000-1000-8000-00805F9B34FB");

    private static final long CONNECT_TIMEOUT_MS = 10_000L;

    /** 连接线程池：socket.connect() 是阻塞调用，且超时后要能被 cancel 掉。 */
    private static final ExecutorService CONNECT_POOL = Executors.newCachedThreadPool(r -> {
        Thread t = new Thread(r, "spp-connect");
        t.setDaemon(true);
        return t;
    });

    private final Context context;
    private final Object writeLock = new Object();
    /** 保证「对端断开」只上报一次。 */
    private final AtomicBoolean disconnectNotified = new AtomicBoolean(false);

    private volatile BluetoothSocket socket;
    private volatile InputStream input;
    private volatile OutputStream output;
    private volatile boolean connected;
    private volatile Callback callback;

    public SppLink(Context context) {
        this.context = context.getApplicationContext();
    }

    @Override
    public String mode() {
        return MODE_SPP;
    }

    @Override
    public boolean isConnected() {
        return connected;
    }

    // ========================================================================
    // 扫描
    // ========================================================================

    @Override
    public void scan(ScanCallback callback) throws LinkException {
        ensureConnectPermission();
        BluetoothAdapter adapter = adapterOrThrow();
        if (!adapter.isEnabled()) {
            throw new LinkException("蓝牙未开启，请先在系统设置中打开");
        }

        List<DeviceInfo> devices = new ArrayList<>();
        try {
            Set<BluetoothDevice> bonded = adapter.getBondedDevices();
            for (BluetoothDevice device : bonded) {
                String name;
                try {
                    name = device.getName();
                } catch (SecurityException e) {
                    name = "";
                }
                devices.add(new DeviceInfo(name, device.getAddress(), true));
            }
        } catch (SecurityException e) {
            throw new LinkException("缺少蓝牙权限，无法读取已配对设备");
        }
        callback.onResult(devices);
    }

    // ========================================================================
    // 连接
    // ========================================================================

    @Override
    public void connect(DeviceInfo device, Callback callback) throws LinkException {
        if (device == null || device.address.isEmpty()) {
            throw new LinkException("未选择设备");
        }
        ensureConnectPermission();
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

        // 建链前必须取消发现，否则 RFCOMM 连接会被 discovery 挤占而超时
        try {
            adapter.cancelDiscovery();
        } catch (SecurityException ignored) {
            // 没权限时 discovery 本来也没在跑
        }

        BluetoothSocket newSocket = createSocket(remote, callback);
        connectWithTimeout(newSocket);

        try {
            this.input = newSocket.getInputStream();
            this.output = newSocket.getOutputStream();
        } catch (IOException e) {
            closeQuietly(newSocket);
            throw new LinkException("获取数据流失败：" + e.getMessage(), e);
        }

        this.socket = newSocket;
        this.callback = callback;
        this.connected = true;
        this.disconnectNotified.set(false);
        callback.onLog("sys", "SPP 链路已建立：" + device.address
                + (device.name.isEmpty() ? "" : "（" + device.name + "）"));
        startReadLoop(newSocket, this.input, callback);
    }

    /**
     * 标准路径走 SDP；个别 HC-04 固件或老机型 SDP 会失败，
     * 回退到固定 channel 1 的隐藏接口（这是 SPP 社区的通用兜底）。
     */
    private static BluetoothSocket createSocket(BluetoothDevice device, Callback callback)
            throws LinkException {
        try {
            return device.createRfcommSocketToServiceRecord(SPP_UUID);
        } catch (IOException first) {
            if (callback != null) {
                callback.onLog("sys", "SDP 建链失败，回退到 channel 1");
            }
            try {
                Method method = device.getClass().getMethod("createRfcommSocket", int.class);
                Object fallback = method.invoke(device, 1);
                if (fallback instanceof BluetoothSocket) {
                    return (BluetoothSocket) fallback;
                }
            } catch (Exception ignored) {
                // 回退也失败，抛下面的原始错误
            }
            throw new LinkException("创建 SPP 通道失败：" + first.getMessage(), first);
        }
    }

    private static void connectWithTimeout(BluetoothSocket socket) throws LinkException {
        Future<?> future = CONNECT_POOL.submit(() -> {
            socket.connect();
            return null;
        });
        try {
            future.get(CONNECT_TIMEOUT_MS, TimeUnit.MILLISECONDS);
        } catch (TimeoutException e) {
            future.cancel(true);
            closeQuietly(socket);
            throw new LinkException("连接超时（10s），请确认模块已上电且在范围内");
        } catch (ExecutionException e) {
            closeQuietly(socket);
            Throwable cause = e.getCause() == null ? e : e.getCause();
            String detail = cause.getMessage() == null ? cause.getClass().getSimpleName() : cause.getMessage();
            throw new LinkException("连接失败：" + detail, cause);
        } catch (InterruptedException e) {
            Thread.currentThread().interrupt();
            closeQuietly(socket);
            throw new LinkException("连接被中断", e);
        }
    }

    // ========================================================================
    // 读循环
    // ========================================================================

    private void startReadLoop(BluetoothSocket socket, InputStream in, Callback callback) {
        Thread thread = new Thread(() -> {
            byte[] buffer = new byte[1024];
            try {
                int n;
                while ((n = in.read(buffer)) != -1) {
                    if (n > 0) {
                        byte[] chunk = new byte[n];
                        System.arraycopy(buffer, 0, chunk, 0, n);
                        callback.onData(chunk);
                    }
                }
                // read 返回 -1：对端正常关闭
                if (isCurrent(socket)) {
                    notifyDisconnected("对端关闭了连接");
                }
            } catch (IOException e) {
                // 老连接的读线程可能在重连之后才退出；必须确认自己仍是当前 socket，
                // 否则会把新链路误报成断开（这是上一版真实的竞态）。
                if (isCurrent(socket)) {
                    notifyDisconnected("读取失败：" + e.getMessage());
                }
            } finally {
                closeQuietly(socket);
                if (isCurrent(socket)) {
                    connected = false;
                }
            }
        }, "spp-read");
        thread.setDaemon(true);
        thread.start();
    }

    /** 判断某个 socket 是否仍是当前活动链路，用于过滤上一代读线程的迟到回调。 */
    private boolean isCurrent(BluetoothSocket socket) {
        return socket != null && this.socket == socket;
    }

    // ========================================================================
    // 发送 / 断开
    // ========================================================================

    @Override
    public void send(String line) throws LinkException {
        OutputStream out = output;
        if (!connected || out == null) {
            throw new LinkException("链路未连接");
        }

        byte[] bytes = line.getBytes(StandardCharsets.UTF_8);
        IOException failure = null;
        synchronized (writeLock) {
            try {
                out.write(bytes);
                out.flush();
            } catch (IOException e) {
                failure = e;
            }
        }
        if (failure != null) {
            // 锁外上报，避免在持有写锁时回调上层
            notifyDisconnected("发送失败：" + failure.getMessage());
            throw new LinkException("发送失败：" + failure.getMessage(), failure);
        }
    }

    @Override
    public void disconnect() {
        connected = false;
        // 主动断开不算「对端断开」，压制读线程的回调
        disconnectNotified.set(true);
        closeQuietly(socket);
        socket = null;
        input = null;
        output = null;
        callback = null;
    }

    private void notifyDisconnected(String reason) {
        if (!disconnectNotified.compareAndSet(false, true)) {
            return;
        }
        connected = false;
        // 异常断链时没人会再关 socket，这里自己清理，避免 fd 泄漏
        BluetoothSocket current = socket;
        socket = null;
        input = null;
        output = null;
        closeQuietly(current);

        Callback cb = callback;
        if (cb != null) {
            cb.onDisconnected(reason);
        }
    }

    // ========================================================================
    // 工具
    // ========================================================================

    private static BluetoothAdapter adapterOrThrow() throws LinkException {
        BluetoothAdapter adapter = BluetoothAdapter.getDefaultAdapter();
        if (adapter == null) {
            throw new LinkException("本机不支持蓝牙");
        }
        return adapter;
    }

    private void ensureConnectPermission() throws LinkException {
        if (Build.VERSION.SDK_INT >= Build.VERSION_CODES.S
                && context.checkSelfPermission(Manifest.permission.BLUETOOTH_CONNECT)
                != PackageManager.PERMISSION_GRANTED) {
            throw new LinkException("缺少蓝牙连接权限，请在系统设置中授予");
        }
    }

    private static void closeQuietly(BluetoothSocket socket) {
        if (socket == null) {
            return;
        }
        try {
            socket.close();
        } catch (IOException ignored) {
            // 关闭失败不影响后续状态重置
        }
    }
}
