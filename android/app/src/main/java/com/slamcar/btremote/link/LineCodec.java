package com.slamcar.btremote.link;

import java.util.ArrayList;
import java.util.List;

/**
 * 字节流 → 完整行 的重组器。
 *
 * 传输层（SPP/BLE）都是字节流，会半包、粘包、任意切分，所以两端都必须自己做行重组。
 * 规则见 protocol.md 第 7 节：
 *   1. 遇 0x0A 切一行
 *   2. 去掉行尾 0x0D（兼容 CRLF）
 *   3. 空行忽略
 *   4. 单行超过 512 字节仍无 0x0A → 整行丢弃，直到下个 0x0A 重新同步
 *   5. 先按 UTF-8 严格解码；不是合法 UTF-8 时退回 ISO-8859-1 逐字节映射
 *
 * 第 5 条为什么不是单纯 UTF-8：UTF-8 解码遇到非法字节会静默折成 U+FFFD，
 * 原始字节永久丢失。而协议调试最需要的恰恰是「那个坏字节到底是什么」——
 * 丢字节、混进日志、电气干扰，三种故障的唯一区别就在那个字节上。
 * 所以：合法 UTF-8（纯 ASCII 帧、中文 JSON 消息）正常解码；
 * 不合法时退回 ISO-8859-1，把 0x00..0xFF 一对一映射成 U+0000..U+00FF，
 * 前端 charCodeAt 拿到的就是真实字节，可以直接打 hex。
 *
 * 纯逻辑，无 Android 依赖，可直接单测。
 */
public final class LineCodec {

    public static final int MAX_LINE_BYTES = 512;

    private static final byte LF = 0x0A;
    private static final byte CR = 0x0D;

    private final byte[] buf = new byte[MAX_LINE_BYTES];
    private int len = 0;
    private boolean discarding = false;

    /**
     * 送入一段字节，返回本次能切出的所有完整行。
     * 返回的列表中不会有 null、空串、也不含行尾换行符。
     */
    public List<String> feed(byte[] data, int offset, int count) {
        List<String> lines = new ArrayList<>();
        if (data == null || count <= 0) {
            return lines;
        }
        int end = Math.min(offset + count, data.length);
        for (int i = offset; i < end; i++) {
            byte b = data[i];
            if (b == LF) {
                if (discarding) {
                    // 超长行的结尾，丢弃并重新同步
                    discarding = false;
                    len = 0;
                    continue;
                }
                emit(lines);
                continue;
            }
            if (discarding) {
                continue;
            }
            if (len >= MAX_LINE_BYTES) {
                // 超长：整行作废，等下一个 \n 重新同步
                discarding = true;
                len = 0;
                continue;
            }
            buf[len++] = b;
        }
        return lines;
    }

    public List<String> feed(byte[] data) {
        return data == null ? new ArrayList<>() : feed(data, 0, data.length);
    }

    public List<String> feed(String text) {
        if (text == null) {
            return new ArrayList<>();
        }
        byte[] bytes = text.getBytes(java.nio.charset.StandardCharsets.UTF_8);
        return feed(bytes, 0, bytes.length);
    }

    private void emit(List<String> out) {
        int n = len;
        len = 0;
        if (n > 0 && buf[n - 1] == CR) {
            n--; // 容忍 CRLF
        }
        if (n == 0) {
            return; // 空行忽略
        }
        // 合法 UTF-8 就正常解码（ASCII 帧、中文 JSON 消息）；
        // 不是合法 UTF-8 说明有坏字节，退回逐字节映射，交给前端打 hex 定位。
        out.add(decode(buf, n));
    }

    private static String decode(byte[] data, int len) {
        try {
            return java.nio.charset.StandardCharsets.UTF_8.newDecoder()
                    .onMalformedInput(java.nio.charset.CodingErrorAction.REPORT)
                    .onUnmappableCharacter(java.nio.charset.CodingErrorAction.REPORT)
                    .decode(java.nio.ByteBuffer.wrap(data, 0, len))
                    .toString();
        } catch (java.nio.charset.CharacterCodingException e) {
            return new String(data, 0, len, java.nio.charset.StandardCharsets.ISO_8859_1);
        }
    }

    /** 缓冲区里尚未凑成整行的残留字节数（用于诊断）。 */
    public int pendingBytes() {
        return len;
    }

    /** 是否正处于丢弃超长行的状态（用于诊断）。 */
    public boolean isDiscarding() {
        return discarding;
    }

    /** 断链或重连时清空，避免上一段连接的残留污染新连接。 */
    public void reset() {
        len = 0;
        discarding = false;
    }
}
