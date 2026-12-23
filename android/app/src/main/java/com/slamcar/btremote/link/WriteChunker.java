package com.slamcar.btremote.link;

import java.util.ArrayList;
import java.util.List;

/**
 * 把一整行拆成 BLE 可直接写出的分片。
 *
 * BLE 单次写入上限是 MTU-3（MTU 23 时即 20 字节）。超过这个长度的写请求会被静默截断，
 * 所以必须由我们主动分片、逐包串行发送、每包等 onCharacteristicWrite 回调再发下一包。
 *
 * 纯逻辑，无 Android 依赖，可直接单测。
 */
public final class WriteChunker {

    /** BLE 默认 MTU，未协商成功时的兜底值。 */
    public static final int DEFAULT_MTU = 23;

    /** ATT 头占用 3 字节。 */
    public static final int ATT_HEADER_BYTES = 3;

    /** 协议规定单行上限，与 LineCodec 保持一致。 */
    public static final int MAX_LINE_BYTES = LineCodec.MAX_LINE_BYTES;

    private WriteChunker() {
    }

    /** 由 MTU 推出单包可写载荷；MTU 非法时回落到默认值。 */
    public static int payloadSizeForMtu(int mtu) {
        int effective = mtu > ATT_HEADER_BYTES ? mtu : DEFAULT_MTU;
        return effective - ATT_HEADER_BYTES;
    }

    /**
     * 把一条逻辑消息切成字节分片。
     *
     * 传入的 line 可以带也可以不带结尾换行，这里统一保证**只有最后一片带 `\n`**，
     * 中间分片绝不插入换行——否则车端会把半行当成完整命令解析。
     *
     * 超过 MAX_LINE_BYTES 的行直接拒绝，返回空列表（调用方负责报错），
     * 避免把一个非法长行发出去导致对端缓冲错乱。
     */
    public static List<byte[]> chunk(String line, int mtu) {
        List<byte[]> chunks = new ArrayList<>();
        if (line == null) {
            return chunks;
        }

        String body = stripLineEnding(line);
        if (body.isEmpty()) {
            return chunks;
        }

        byte[] bodyBytes = body.getBytes(java.nio.charset.StandardCharsets.UTF_8);
        if (bodyBytes.length > MAX_LINE_BYTES) {
            return chunks;
        }

        int payload = payloadSizeForMtu(mtu);
        int total = bodyBytes.length + 1; // +1 给结尾换行

        int pos = 0;
        while (pos < bodyBytes.length) {
            int take = Math.min(payload, bodyBytes.length - pos);
            boolean isLast = (pos + take) >= bodyBytes.length;

            byte[] out;
            if (isLast) {
                out = new byte[take + 1];
                System.arraycopy(bodyBytes, pos, out, 0, take);
                out[take] = (byte) '\n';
            } else {
                out = new byte[take];
                System.arraycopy(bodyBytes, pos, out, 0, take);
            }
            chunks.add(out);
            pos += take;
        }

        // body 非空时上面循环必然至少产出一片；防御性兜底
        if (chunks.isEmpty() && total > 0) {
            chunks.add(new byte[] { (byte) '\n' });
        }
        return chunks;
    }

    public static List<byte[]> chunk(String line) {
        return chunk(line, DEFAULT_MTU);
    }

    private static String stripLineEnding(String s) {
        int end = s.length();
        while (end > 0 && (s.charAt(end - 1) == '\n' || s.charAt(end - 1) == '\r')) {
            end--;
        }
        return s.substring(0, end);
    }
}
