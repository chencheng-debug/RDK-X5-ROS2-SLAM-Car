package com.slamcar.btremote.link;

import static org.junit.Assert.assertArrayEquals;
import static org.junit.Assert.assertEquals;
import static org.junit.Assert.assertTrue;

import org.junit.Test;

import java.nio.charset.StandardCharsets;
import java.util.List;

public class WriteChunkerTest {

    /**
     * 按字节拼接后再整体解码。
     * 不能逐片解码再拼接——分片可能把 UTF-8 多字节字符切开，逐片解码会产生乱码，
     * 而真实接收端是累积字节、在行边界才解码的。
     */
    private static String join(List<byte[]> chunks) {
        int total = 0;
        for (byte[] b : chunks) {
            total += b.length;
        }
        byte[] all = new byte[total];
        int pos = 0;
        for (byte[] b : chunks) {
            System.arraycopy(b, 0, all, pos, b.length);
            pos += b.length;
        }
        return new String(all, StandardCharsets.UTF_8);
    }

    @Test
    public void payloadSizeFromMtu() {
        assertEquals(20, WriteChunker.payloadSizeForMtu(23));
        assertEquals(244, WriteChunker.payloadSizeForMtu(247));
        assertEquals(20, WriteChunker.payloadSizeForMtu(0));
        assertEquals(20, WriteChunker.payloadSizeForMtu(-5));
        assertEquals(20, WriteChunker.payloadSizeForMtu(3));
    }

    @Test
    public void shortFrameIsSingleChunk() {
        List<byte[]> chunks = WriteChunker.chunk("v25,80,1234", 23);
        assertEquals(1, chunks.size());
        assertEquals("v25,80,1234\n", new String(chunks.get(0), StandardCharsets.UTF_8));
        assertTrue("单包必须 <= MTU-3", chunks.get(0).length <= 20);
    }

    @Test
    public void stopFrameIsSingleChunk() {
        List<byte[]> chunks = WriteChunker.chunk("s", 23);
        assertEquals(1, chunks.size());
        assertArrayEquals(new byte[] { 's', '\n' }, chunks.get(0));
    }

    @Test
    public void everyChunkRespectsMtuLimit() {
        List<byte[]> chunks = WriteChunker.chunk(
                "{\"t\":\"slam\",\"cmd\":\"save\",\"name\":\"lab_1f\",\"id\":11}", 23);
        assertTrue("应当被分成多片", chunks.size() > 1);
        for (byte[] c : chunks) {
            assertTrue("分片超限: " + c.length, c.length <= 20);
        }
        assertEquals("{\"t\":\"slam\",\"cmd\":\"save\",\"name\":\"lab_1f\",\"id\":11}\n", join(chunks));
    }

    @Test
    public void onlyLastChunkCarriesNewline() {
        List<byte[]> chunks = WriteChunker.chunk(
                "{\"t\":\"ack\",\"id\":11,\"ok\":true,\"msg\":\"map saved\"}", 23);
        for (int i = 0; i < chunks.size(); i++) {
            String s = new String(chunks.get(i), StandardCharsets.UTF_8);
            boolean isLast = (i == chunks.size() - 1);
            if (isLast) {
                assertTrue("最后一片必须以换行结尾", s.endsWith("\n"));
            } else {
                assertTrue("中间片不得含换行: [" + s + "]", !s.contains("\n"));
            }
        }
    }

    @Test
    public void reassembledContentMatchesOriginal() {
        String line = "S-25,-150,118,1,18342";
        List<byte[]> chunks = WriteChunker.chunk(line, 23);
        assertEquals(line + "\n", join(chunks));
    }

    @Test
    public void lineEndingInInputIsNormalized() {
        assertEquals("v1,2,3\n", join(WriteChunker.chunk("v1,2,3\n", 23)));
        assertEquals("v1,2,3\n", join(WriteChunker.chunk("v1,2,3\r\n", 23)));
        assertEquals("v1,2,3\n", join(WriteChunker.chunk("v1,2,3\r", 23)));
    }

    @Test
    public void largeMtuKeepsSingleChunk() {
        List<byte[]> chunks = WriteChunker.chunk(
                "{\"t\":\"slam\",\"cmd\":\"save\",\"name\":\"lab_1f\",\"id\":11}", 247);
        assertEquals(1, chunks.size());
    }

    @Test
    public void emptyAndNullProduceNothing() {
        assertTrue(WriteChunker.chunk(null, 23).isEmpty());
        assertTrue(WriteChunker.chunk("", 23).isEmpty());
        assertTrue(WriteChunker.chunk("\n", 23).isEmpty());
        assertTrue(WriteChunker.chunk("\r\n", 23).isEmpty());
    }

    @Test
    public void overlongLineIsRejected() {
        StringBuilder sb = new StringBuilder();
        for (int i = 0; i < WriteChunker.MAX_LINE_BYTES + 1; i++) {
            sb.append('z');
        }
        assertTrue("超长行必须拒绝", WriteChunker.chunk(sb.toString(), 23).isEmpty());
    }

    @Test
    public void exactlyMaxLengthIsAccepted() {
        StringBuilder sb = new StringBuilder();
        for (int i = 0; i < WriteChunker.MAX_LINE_BYTES; i++) {
            sb.append('z');
        }
        List<byte[]> chunks = WriteChunker.chunk(sb.toString(), 23);
        assertTrue(!chunks.isEmpty());
        assertEquals(WriteChunker.MAX_LINE_BYTES + 1, join(chunks).length());
    }

    @Test
    public void utf8MultiByteIsNotSplitMidCharacterByLengthCheck() {
        // 中文在 UTF-8 里占 3 字节；分片按字节切，重组后必须还原
        String line = "{\"t\":\"err\",\"msg\":\"建图未运行\"}";
        List<byte[]> chunks = WriteChunker.chunk(line, 23);
        assertEquals(line + "\n", join(chunks));
        for (byte[] c : chunks) {
            assertTrue(c.length <= 20);
        }
    }
}
