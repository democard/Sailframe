package dev.sailframe.remote.engine;

import static org.junit.Assert.assertArrayEquals;
import static org.junit.Assert.assertEquals;
import static org.junit.Assert.assertNotNull;
import static org.junit.Assert.assertNull;

import java.nio.charset.StandardCharsets;
import org.junit.Test;

public final class FileTransferTest {
    @Test
    public void sanitizeFilenameStripsTraversalAndReservedNames() {
        assertEquals("_CON.txt", FileTransfer.sanitizeFilename("../../evil\\..\\CON.txt"));
        assertEquals("a_b_c_d_e_f_g_h.pdf", FileTransfer.sanitizeFilename("a<b>c:d\"e|f?g*h.pdf"));
        assertEquals("file.bin", FileTransfer.sanitizeFilename("...  "));
        assertEquals("中文测试.png", FileTransfer.sanitizeFilename("中文测试.png"));
    }

    @Test
    public void chunkEncodeDecodeRoundTrip() {
        byte[] payload = "sailframe chunk payload".getBytes(StandardCharsets.UTF_8);
        byte[] frame = FileTransfer.encodeChunk(4, 131072L, payload, payload.length);
        FileTransfer.DecodedChunk decoded = FileTransfer.decodeChunk(frame);
        assertNotNull(decoded);
        assertEquals(4, decoded.header.id);
        assertEquals(131072L, decoded.header.offset);
        assertEquals(payload.length, decoded.header.length);
        assertArrayEquals(payload, decoded.payload);

        byte[] truncated = new byte[frame.length - 1];
        System.arraycopy(frame, 0, truncated, 0, truncated.length);
        assertNull(FileTransfer.decodeChunk(truncated));

        byte[] badMagic = frame.clone();
        badMagic[0] = 'X';
        assertNull(FileTransfer.decodeChunk(badMagic));
    }

    @Test
    public void mediaPressureScalesActiveWindow() {
        // Test window sizing without touching Android Context via a direct pure check.
        assertEquals(2L * FileTransfer.CHUNK_SIZE, FileTransfer.BUSY_WINDOW_BYTES);
        assertEquals(16L * FileTransfer.CHUNK_SIZE, FileTransfer.IDLE_WINDOW_BYTES);
    }
}
