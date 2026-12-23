package com.slamcar.btremote.bridge;

import android.webkit.JavascriptInterface;
import android.webkit.WebView;

import com.slamcar.btremote.link.DeviceInfo;
import com.slamcar.btremote.link.Link;
import com.slamcar.btremote.link.LinkException;
import com.slamcar.btremote.link.LinkManager;

import org.json.JSONArray;
import org.json.JSONException;
import org.json.JSONObject;

import java.util.ArrayList;
import java.util.Iterator;
import java.util.List;
import java.util.Map;
import java.util.concurrent.ConcurrentHashMap;
import java.util.concurrent.ExecutorService;
import java.util.concurrent.Executors;
import java.util.concurrent.ScheduledExecutorService;
import java.util.concurrent.ScheduledFuture;
import java.util.concurrent.TimeUnit;
import java.util.concurrent.atomic.AtomicInteger;

/**
 * JS ↔ 原生桥接。
 *
 * 前端契约（见 assets/app_phone/src/bridge.js）：
 *   前端 → 原生  AppLinkAndroid.postMessage(JSON.stringify({ id, type, payload }))
 *   原生 → 前端  { id, ok, result } / { id, ok:false, error }
 *               { event:"data", data } / { event:"disconnect", error }
 *   推送入口 window.__slamcarDispatch(jsonString)
 *
 * 线程约定：@JavascriptInterface 跑在 WebView 的 JavaBridge 线程，不能做阻塞 IO，
 * 所以所有命令串行投递到单线程 worker；回推 JS 一律 webView.post() 回主线程。
 */
public final class WebBridge implements LinkManager.Listener {

    private static final long ACK_TIMEOUT_MS = 2000L;

    private final WebView webView;
    private final LinkManager links;

    private final ExecutorService worker = Executors.newSingleThreadExecutor(r -> {
        Thread t = new Thread(r, "slamcar-bridge");
        t.setDaemon(true);
        return t;
    });
    private final ScheduledExecutorService timer = Executors.newSingleThreadScheduledExecutor(r -> {
        Thread t = new Thread(r, "slamcar-ack-timer");
        t.setDaemon(true);
        return t;
    });

    private final AtomicInteger nextProtocolId = new AtomicInteger(1);
    private final Map<Integer, PendingSlam> pending = new ConcurrentHashMap<>();
    /**
     * 超时诊断：这条请求发出后收到了几条 JSON、最后一条是什么。
     * 没有这两个数，「超时」分不清是「车端没回」还是「回了但 id 不匹配」，
     * 而这两种情况的修法完全相反。
     */
    private volatile int jsonSeen;
    private volatile String lastJsonLine = "";

    private static final class PendingSlam {
        final int jsId;
        final String cmd;
        ScheduledFuture<?> timeout;

        PendingSlam(int jsId, String cmd) {
            this.jsId = jsId;
            this.cmd = cmd;
        }
    }

    public WebBridge(WebView webView, LinkManager links) {
        this.webView = webView;
        this.links = links;
        this.links.setListener(this);
    }

    // ========================================================================
    // 前端入口
    // ========================================================================

    @JavascriptInterface
    public void postMessage(String raw) {
        if (raw == null) {
            return;
        }
        worker.execute(() -> handle(raw));
    }

    private void handle(String raw) {
        int id;
        String type;
        JSONObject payload;
        try {
            JSONObject request = new JSONObject(raw);
            id = request.optInt("id", -1);
            type = request.optString("type", "");
            payload = request.optJSONObject("payload");
            if (payload == null) {
                payload = new JSONObject();
            }
        } catch (JSONException e) {
            return; // 前端不会收到无法解析的请求 id，无法应答
        }

        switch (type) {
            case "scan":
                doScan(id, payload);
                break;
            case "connect":
                doConnect(id, payload);
                break;
            case "disconnect":
                doDisconnect(id);
                break;
            case "sendText":
                doSendText(id, payload);
                break;
            case "slam":
                doSlam(id, payload);
                break;
            default:
                fail(id, "unknown command: " + type);
                break;
        }
    }

    private void doScan(int id, JSONObject payload) {
        String mode = payload.optString("mode", Link.MODE_SPP);
        links.scan(mode, new Link.ScanCallback() {
            @Override
            public void onResult(List<DeviceInfo> devices) {
                JSONArray array = new JSONArray();
                for (DeviceInfo device : devices == null ? new ArrayList<DeviceInfo>() : devices) {
                    try {
                        array.put(device.toJson());
                    } catch (JSONException ignored) {
                        // 单条坏设备不影响整次扫描结果
                    }
                }
                JSONObject result = new JSONObject();
                try {
                    result.put("devices", array);
                } catch (JSONException ignored) {
                }
                onLog("sys", "扫描完成：" + array.length() + " 台设备");
                ok(id, result);
            }

            @Override
            public void onError(String message) {
                fail(id, message == null ? "扫描失败" : message);
            }
        });
    }

    private void doConnect(int id, JSONObject payload) {
        DeviceInfo device = DeviceInfo.fromJson(payload.optJSONObject("device"));
        String mode = payload.optString("mode", Link.MODE_SPP);
        if (device == null || device.address.isEmpty()) {
            fail(id, "未选择设备");
            return;
        }
        try {
            links.connect(mode, device);
            JSONObject result = new JSONObject();
            try {
                result.put("label", device.name.isEmpty() ? device.address : device.name);
            } catch (JSONException ignored) {
            }
            ok(id, result);
        } catch (LinkException e) {
            fail(id, e.getMessage());
        }
    }

    private void doDisconnect(int id) {
        // 断链前先把急停写出去；LinkManager.disconnect() 是幂等的
        try {
            links.send("s");
        } catch (LinkException ignored) {
            // 已断链时不必再发
        }
        links.disconnect();
        ok(id, new JSONObject());
    }

    private void doSendText(int id, JSONObject payload) {
        String text = payload.optString("text", "");
        try {
            links.send(text);
            JSONObject result = new JSONObject();
            try {
                result.put("bytes", text.getBytes(java.nio.charset.StandardCharsets.UTF_8).length);
            } catch (JSONException ignored) {
            }
            ok(id, result);
        } catch (LinkException e) {
            fail(id, e.getMessage());
        }
    }

    /**
     * 建图命令走 JSON 帧，必须等车端 ack/err 再回前端（协议 3.5 节）。
     * 前端只关心 cmd / name，id 由这里分配，车端原样带回。
     */
    private void doSlam(int id, JSONObject payload) {
        String cmd = payload.optString("cmd", "");
        if (!"start".equals(cmd) && !"pause".equals(cmd) && !"resume".equals(cmd)
                && !"stop".equals(cmd) && !"save".equals(cmd)) {
            fail(id, "bad params: unknown slam cmd");
            return;
        }

        int protocolId = nextProtocolId.getAndIncrement();
        PendingSlam pendingSlam = new PendingSlam(id, cmd);
        pending.put(protocolId, pendingSlam);
        jsonSeen = 0;
        lastJsonLine = "";

        JSONObject frame = new JSONObject();
        try {
            frame.put("t", "slam");
            frame.put("cmd", cmd);
            if ("save".equals(cmd)) {
                String name = payload.optString("name", "");
                if (!name.isEmpty()) {
                    frame.put("name", name);
                }
            }
            frame.put("id", protocolId);
        } catch (JSONException e) {
            pending.remove(protocolId);
            fail(id, "bad params");
            return;
        }

        try {
            links.send(frame.toString());
        } catch (LinkException e) {
            pending.remove(protocolId);
            fail(id, e.getMessage());
            return;
        }

        pendingSlam.timeout = timer.schedule(() -> {
            if (pending.remove(protocolId) != null) {
                int seen = jsonSeen;
                String last = lastJsonLine;
                if (seen == 0) {
                    fail(id, "车端应答超时：2s 内没收到任何 JSON（id=" + protocolId + "），命令可能没到车端");
                } else {
                    String tail = last.length() > 60 ? last.substring(0, 60) : last;
                    fail(id, "车端应答超时：收到 " + seen + " 条 JSON，但没有 id=" + protocolId
                            + " 的应答，最后一条是 " + tail);
                }
            }
        }, ACK_TIMEOUT_MS, TimeUnit.MILLISECONDS);
    }

    // ========================================================================
    // 链路上行
    // ========================================================================

    @Override
    public void onLine(String line) {
        // 先推给前端做日志/状态解析
        JSONObject event = new JSONObject();
        try {
            event.put("event", "data");
            event.put("data", line + "\n");
        } catch (JSONException ignored) {
            return;
        }
        dispatch(event);

        // 再尝试匹配 slam ack/err
        if (line.isEmpty() || line.charAt(0) != '{') {
            return;
        }
        jsonSeen += 1;
        lastJsonLine = line;
        try {
            JSONObject frame = new JSONObject(line);
            String t = frame.optString("t", "");
            // "ok" 是早期固件对 ack 的写法，语义完全一样：命令已执行。
            // 只认 "ack" 的后果是命令真的执行了、界面却报「车端应答超时」，
            // 而且 2 秒后才报——排查时几乎无法和「命令没生效」区分。
            boolean isAck = "ack".equals(t) || "ok".equals(t);
            boolean isErr = "err".equals(t);
            if (!isAck && !isErr) {
                return;
            }
            int protocolId = frame.optInt("id", -1);
            PendingSlam pendingSlam = pending.remove(protocolId);
            if (pendingSlam == null) {
                if (isAck || isErr) {
                    onLog("sys", "已忽略未匹配的应答（id=" + protocolId + "，t=" + t + "），通常是对应请求已超时");
                }
                return;
            }
            if (pendingSlam.timeout != null) {
                pendingSlam.timeout.cancel(false);
            }
            if (isAck) {
                JSONObject result = new JSONObject();
                result.put("msg", frame.optString("msg", "ok"));
                ok(pendingSlam.jsId, result);
            } else {
                fail(pendingSlam.jsId, frame.optString("msg", "车端报错"));
            }
        } catch (JSONException ignored) {
            // 非法 JSON 行已推给前端记录，这里不额外报错
        }
    }

    @Override
    public void onDisconnected(String reason) {
        failAllPending(reason == null ? "链路已断开" : reason);
        JSONObject event = new JSONObject();
        try {
            event.put("event", "disconnect");
            event.put("error", reason == null ? "链路已断开" : reason);
        } catch (JSONException ignored) {
            return;
        }
        dispatch(event);
    }

    @Override
    public void onLog(String level, String message) {
        JSONObject event = new JSONObject();
        try {
            event.put("event", "log");
            event.put("level", level == null ? "sys" : level);
            event.put("text", message == null ? "" : message);
        } catch (JSONException ignored) {
            return;
        }
        dispatch(event);
    }

    private void failAllPending(String reason) {
        Iterator<Map.Entry<Integer, PendingSlam>> it = pending.entrySet().iterator();
        while (it.hasNext()) {
            Map.Entry<Integer, PendingSlam> entry = it.next();
            it.remove();
            PendingSlam value = entry.getValue();
            if (value.timeout != null) {
                value.timeout.cancel(false);
            }
            fail(value.jsId, reason);
        }
    }

    // ========================================================================
    // 生命周期辅助
    // ========================================================================

    /** App 退后台 / 屏灭时由 Activity 调用，立即写急停帧。 */
    public void sendLifecycleStop() {
        worker.execute(() -> {
            try {
                links.send("s");
            } catch (LinkException ignored) {
                // 未连接时无需停车
            }
        });
    }

    public void destroy() {
        failAllPending("App 已退出");
        worker.shutdownNow();
        timer.shutdownNow();
    }

    // ========================================================================
    // JS 回推
    // ========================================================================

    private void ok(int id, JSONObject result) {
        JSONObject message = new JSONObject();
        try {
            message.put("id", id);
            message.put("ok", true);
            message.put("result", result == null ? new JSONObject() : result);
        } catch (JSONException ignored) {
            return;
        }
        dispatch(message);
    }

    private void fail(int id, String error) {
        JSONObject message = new JSONObject();
        try {
            message.put("id", id);
            message.put("ok", false);
            message.put("error", error == null ? "原生操作失败" : error);
        } catch (JSONException ignored) {
            return;
        }
        dispatch(message);
    }

    private void dispatch(JSONObject message) {
        String json = message.toString();
        webView.post(() -> webView.evaluateJavascript(
                "window.__slamcarDispatch && window.__slamcarDispatch(" + JSONObject.quote(json) + ")",
                null));
    }
}
