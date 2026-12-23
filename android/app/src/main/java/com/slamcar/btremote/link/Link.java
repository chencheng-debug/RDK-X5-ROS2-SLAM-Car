package com.slamcar.btremote.link;

/**
 * 链路抽象：SPP 与 BLE 各提供一个实现，上层（LinkManager / WebBridge / 前端）对链路无感知。
 *
 * 约定：
 *   - 所有方法都不在主线程做阻塞 IO；实现方自己开线程。
 *   - send() 收的是**一整行**（可能已带或不带 \n），由实现方负责按链路特性分片：
 *     SPP 直接整行写，BLE 用 WriteChunker 切成 MTU-3 的片串行写。
 *   - 收到的原始字节交给 listener.onData()，由 LinkManager 统一做行重组。
 */
public interface Link {

    String MODE_SPP = "spp";
    String MODE_BLE = "ble";

    String mode();

    /** 连接；失败抛 LinkException，不得回调 onDisconnected（连接未建立不算断开）。 */
    void connect(DeviceInfo device, Callback callback) throws LinkException;

    /** 断开，必须幂等。 */
    void disconnect();

    boolean isConnected();

    /** 写出一整行；实现方保证 \n 结尾且线程安全。 */
    void send(String line) throws LinkException;

    /** 扫描设备；SPP 列已配对，BLE 做主动扫描。 */
    void scan(ScanCallback callback) throws LinkException;

    interface Callback {
        void onData(byte[] data);

        void onDisconnected(String reason);

        /**
         * 链路内部的关键事件（MTU、profile、失败原因等），用于前端诊断日志。
         * 默认空实现，避免每个实现都被迫关心日志。
         */
        default void onLog(String level, String message) {
        }
    }

    interface ScanCallback {
        void onResult(java.util.List<DeviceInfo> devices);

        void onError(String message);
    }
}
