package com.slamcar.btremote.link;

import java.nio.charset.StandardCharsets;
import java.util.ArrayList;
import java.util.HashMap;
import java.util.List;
import java.util.Map;

/**
 * 链路管理器：持有当前活动链路，向上提供与链路类型无关的 scan/connect/send/disconnect。
 *
 * 这一层承担两件跨链路的公共职责：
 *   1. 用 LineCodec 把底层字节流重组为整行，再交给上层（WebBridge）推送给前端；
 *   2. 统一管理断链清理（重置重组缓冲、置空活动链路、上报告警）。
 *
 * 具体链路通过 register() 注入。当前阶段尚未接入 SppLink/BleLink，
 * 未注册的模式会明确报错，而不是静默失败——这样真机上能一眼看出还差哪一步。
 */
public final class LinkManager {

    /** 上行给 WebBridge 的整行事件。 */
    public interface Listener {
        void onLine(String line);

        void onDisconnected(String reason);

        default void onLog(String level, String message) {
        }
    }

    private final Map<String, Link> links = new HashMap<>();
    private final LineCodec codec = new LineCodec();
    /** LineCodec 会被读线程（feed）与命令线程（reset）同时访问，单独一把锁。 */
    private final Object codecLock = new Object();

    private volatile Link active;
    private volatile Listener listener;

    public void register(Link link) {
        if (link != null) {
            links.put(link.mode(), link);
        }
    }

    public void setListener(Listener listener) {
        this.listener = listener;
    }

    public boolean isConnected() {
        Link link = active;
        return link != null && link.isConnected();
    }

    public String activeMode() {
        Link link = active;
        return link == null ? null : link.mode();
    }

    public synchronized void scan(String mode, Link.ScanCallback callback) {
        Link link = links.get(mode);
        if (link == null) {
            callback.onError(describeMissing(mode) + "，扫描暂不可用");
            return;
        }
        log("sys", "开始扫描：" + mode.toUpperCase());
        try {
            link.scan(callback);
        } catch (LinkException e) {
            log("err", e.getMessage());
            callback.onError(e.getMessage());
        }
    }

    public synchronized void connect(String mode, DeviceInfo device) throws LinkException {
        Link link = links.get(mode);
        if (link == null) {
            throw new LinkException(describeMissing(mode) + "，连接暂不可用");
        }
        disconnectInternal();

        String label = device.name == null || device.name.isEmpty() ? device.address : device.name;
        log("sys", "连接 " + mode.toUpperCase() + "：" + label);

        try {
            link.connect(device, new Link.Callback() {
            @Override
            public void onData(byte[] data) {
                Listener current = listener;
                if (current == null) {
                    return;
                }
                java.util.List<String> lines;
                synchronized (codecLock) {
                    lines = codec.feed(data);
                }
                for (String line : lines) {
                    current.onLine(line);
                }
            }

            @Override
            public void onDisconnected(String reason) {
                synchronized (codecLock) {
                    codec.reset();
                }
                synchronized (LinkManager.this) {
                    if (active == link) {
                        active = null;
                    }
                }
                Listener current = listener;
                if (current != null) {
                    current.onDisconnected(reason == null ? "链路已断开" : reason);
                }
            }

            @Override
            public void onLog(String level, String message) {
                LinkManager.this.log(level, message);
            }
            });
        } catch (LinkException e) {
            log("err", "连接失败：" + e.getMessage());
            throw e;
        }
        active = link;
        synchronized (codecLock) {
            codec.reset();
        }
        log("sys", "链路已建立：" + mode.toUpperCase());
    }

    private void log(String level, String message) {
        Listener current = listener;
        if (current != null && message != null && !message.isEmpty()) {
            current.onLog(level, message);
        }
    }

    public synchronized void disconnect() {
        disconnectInternal();
    }

    private void disconnectInternal() {
        Link link = active;
        active = null;
        synchronized (codecLock) {
            codec.reset();
        }
        if (link != null) {
            link.disconnect();
        }
    }

    /**
     * 发送一行。前端已经统一在末尾加 \n，这里做防御性补齐，
     * 保证无论谁调用，车端收到的都是一条完整帧。
     */
    public synchronized void send(String line) throws LinkException {
        Link link = active;
        if (link == null || !link.isConnected()) {
            throw new LinkException("链路未连接");
        }
        if (line == null || line.isEmpty()) {
            return;
        }
        String frame = line.endsWith("\n") ? line : line + "\n";
        if (frame.getBytes(StandardCharsets.UTF_8).length > LineCodec.MAX_LINE_BYTES) {
            throw new LinkException("帧超过 512 字节，已拒绝发送");
        }
        link.send(frame);
    }

    private static String describeMissing(String mode) {
        if (Link.MODE_BLE.equals(mode)) {
            return "BLE 链路（BleLink）尚未实现";
        }
        if (Link.MODE_SPP.equals(mode)) {
            return "SPP 链路（SppLink）尚未实现";
        }
        return "未知链路模式：" + mode;
    }
}
