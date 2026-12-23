package com.slamcar.btremote.link;

import static org.junit.Assert.assertEquals;
import static org.junit.Assert.assertFalse;
import static org.junit.Assert.assertTrue;

import org.junit.Test;

import java.util.List;

public class LineCodecTest {

    private static final byte[] NONE = new byte[0];

    @Test
    public void singleCompleteLine() {
        LineCodec c = new LineCodec();
        List<String> out = c.feed("v25,80,1234\n");
        assertEquals(1, out.size());
        assertEquals("v25,80,1234", out.get(0));
    }

    @Test
    public void multipleLinesInOneChunk() {
        LineCodec c = new LineCodec();
        List<String> out = c.feed("v1,2,3\ns\nh99\n");
        assertEquals(3, out.size());
        assertEquals("v1,2,3", out.get(0));
        assertEquals("s", out.get(1));
        assertEquals("h99", out.get(2));
    }

    @Test
    public void halfPacketIsHeld() {
        LineCodec c = new LineCodec();
        assertTrue(c.feed("v25,80,").isEmpty());
        assertEquals(7, c.pendingBytes());

        List<String> out = c.feed("1234\n");
        assertEquals(1, out.size());
        assertEquals("v25,80,1234", out.get(0));
        assertEquals(0, c.pendingBytes());
    }

    @Test
    public void byteByByteDelivery() {
        LineCodec c = new LineCodec();
        String msg = "S25,80,118,1,18342\n";
        int emitted = 0;
        for (int i = 0; i < msg.length(); i++) {
            List<String> out = c.feed(msg.substring(i, i + 1));
            emitted += out.size();
            if (i < msg.length() - 1) {
                assertTrue("不应提前切出行", out.isEmpty());
            }
        }
        assertEquals(1, emitted);
    }

    @Test
    public void crlfIsTolerated() {
        LineCodec c = new LineCodec();
        List<String> out = c.feed("v1,2,3\r\ns\r\n");
        assertEquals(2, out.size());
        assertEquals("v1,2,3", out.get(0));
        assertEquals("s", out.get(1));
    }

    @Test
    public void emptyLinesIgnored() {
        LineCodec c = new LineCodec();
        List<String> out = c.feed("\n\n\nv1,2,3\n\n");
        assertEquals(1, out.size());
        assertEquals("v1,2,3", out.get(0));
    }

    @Test
    public void emptyCrlfLineIgnored() {
        LineCodec c = new LineCodec();
        List<String> out = c.feed("\r\n\r\nv1,2,3\r\n");
        assertEquals(1, out.size());
        assertEquals("v1,2,3", out.get(0));
    }

    @Test
    public void overlongLineIsDiscarded() {
        LineCodec c = new LineCodec();
        StringBuilder sb = new StringBuilder();
        for (int i = 0; i < LineCodec.MAX_LINE_BYTES + 50; i++) {
            sb.append('x');
        }
        sb.append('\n');

        List<String> out = c.feed(sb.toString());
        assertTrue("超长行必须被丢弃", out.isEmpty());
        assertFalse(c.isDiscarding());

        // 之后应能正常重新同步
        out = c.feed("s\n");
        assertEquals(1, out.size());
        assertEquals("s", out.get(0));
    }

    @Test
    public void overlongLineSplitAcrossChunksResyncs() {
        LineCodec c = new LineCodec();
        StringBuilder sb = new StringBuilder();
        for (int i = 0; i < LineCodec.MAX_LINE_BYTES + 10; i++) {
            sb.append('y');
        }
        // 前半段没有换行
        assertTrue(c.feed(sb.substring(0, 300)).isEmpty());
        assertTrue(c.feed(sb.substring(300)).isEmpty());
        assertTrue("应进入丢弃状态", c.isDiscarding());

        List<String> out = c.feed("\nS1,2,3,0,0\n");
        assertEquals(1, out.size());
        assertEquals("S1,2,3,0,0", out.get(0));
        assertFalse(c.isDiscarding());
    }

    @Test
    public void exactlyMaxLengthLineIsAccepted() {
        LineCodec c = new LineCodec();
        StringBuilder sb = new StringBuilder();
        for (int i = 0; i < LineCodec.MAX_LINE_BYTES; i++) {
            sb.append('a');
        }
        List<String> out = c.feed(sb.toString() + "\n");
        assertEquals(1, out.size());
        assertEquals(LineCodec.MAX_LINE_BYTES, out.get(0).length());
    }

    @Test
    public void maxLengthPlusOneIsDiscarded() {
        LineCodec c = new LineCodec();
        StringBuilder sb = new StringBuilder();
        for (int i = 0; i < LineCodec.MAX_LINE_BYTES + 1; i++) {
            sb.append('a');
        }
        List<String> out = c.feed(sb.toString() + "\n");
        assertTrue(out.isEmpty());
    }

    @Test
    public void utf8ChineseSurvivesReassembly() {
        LineCodec c = new LineCodec();
        String msg = "{\"t\":\"err\",\"msg\":\"建图未运行\"}\n";
        byte[] bytes = msg.getBytes(java.nio.charset.StandardCharsets.UTF_8);

        // 按字节切开，模拟把多字节汉字从中间截断
        List<String> out = c.feed(bytes, 0, bytes.length / 2);
        assertTrue(out.isEmpty());
        out = c.feed(bytes, bytes.length / 2, bytes.length - bytes.length / 2);

        assertEquals(1, out.size());
        assertEquals("{\"t\":\"err\",\"msg\":\"建图未运行\"}", out.get(0));
    }

    @Test
    public void resetClearsPartial() {
        LineCodec c = new LineCodec();
        c.feed("partial");
        assertEquals(7, c.pendingBytes());

        c.reset();
        assertEquals(0, c.pendingBytes());

        List<String> out = c.feed("s\n");
        assertEquals(1, out.size());
        assertEquals("s", out.get(0));
    }

    @Test
    public void nullAndEmptyInputAreSafe() {
        LineCodec c = new LineCodec();
        assertTrue(c.feed((byte[]) null).isEmpty());
        assertEquals(NONE.length, c.feed(new byte[0]).size());
        assertTrue(c.feed((String) null).isEmpty());
        assertTrue(c.feed("").isEmpty());
    }

    @Test
    public void jsonLineWithBracesParsedAsSingleLine() {
        LineCodec c = new LineCodec();
        List<String> out = c.feed("{\"t\":\"slam\",\"cmd\":\"save\",\"name\":\"lab_1f\",\"id\":11}\n");
        assertEquals(1, out.size());
        assertTrue(out.get(0).startsWith("{"));
    }

    /**
     * 坏字节不能被解码吞掉。真实场景：T 帧里 '+' (0x2B) 被顶成 0xAB，
     * 校验必然失败；如果解码阶段折成 U+FFFD，前端 hex 打出来就是 EF BF BD，
     * 那个真正的坏字节就永远查不到了。
     */
    @Test
    public void invalidByteSurvivesAsRawByte() {
        LineCodec c = new LineCodec();
        byte[] frame = {
                'T', ',', '+', '0', '1', '2', ',', '-', '0', '1', '1', ',', '1', '*', '8', '6',
                (byte) 0xAB, '\n',
        };
        List<String> out = c.feed(frame);
        assertEquals(1, out.size());
        String line = out.get(0);
        assertEquals(17, line.length());
        assertEquals(0xAB, line.charAt(16) & 0xFF);
    }

    /** 合法 UTF-8（含中文的 JSON 消息）仍要正常解码，不能因为上面那条就全退化成乱码。 */
    @Test
    public void validUtf8ChineseStillDecodes() {
        LineCodec c = new LineCodec();
        byte[] bytes = "{\"t\":\"err\",\"msg\":\"不支持\"}\n"
                .getBytes(java.nio.charset.StandardCharsets.UTF_8);
        List<String> out = c.feed(bytes);
        assertEquals(1, out.size());
        assertEquals("{\"t\":\"err\",\"msg\":\"不支持\"}", out.get(0));
    }
}
