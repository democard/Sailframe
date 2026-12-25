package dev.sailframe.remote.engine;

import android.content.ContentResolver;
import android.content.ContentValues;
import android.content.Context;
import android.database.Cursor;
import android.net.Uri;
import android.os.Build;
import android.os.Environment;
import android.provider.MediaStore;
import android.provider.OpenableColumns;
import java.io.File;
import java.io.FileOutputStream;
import java.io.IOException;
import java.io.InputStream;
import java.io.OutputStream;
import java.nio.charset.StandardCharsets;
import java.security.MessageDigest;
import java.util.ArrayDeque;
import java.util.ArrayList;
import java.util.Arrays;
import java.util.Collections;
import java.util.Deque;
import java.util.LinkedHashMap;
import java.util.List;
import java.util.Locale;
import java.util.Map;
import java.util.Set;
import java.util.concurrent.ScheduledFuture;
import java.util.concurrent.ScheduledThreadPoolExecutor;
import java.util.concurrent.TimeUnit;
import java.util.concurrent.atomic.AtomicBoolean;
import org.json.JSONException;
import org.json.JSONObject;

/**
 * Bidirectional file transfer over MiniRTC reliable "file" & "file_feedback" streams.
 * Disk I/O runs on a dedicated worker thread; Android allocates even transfer IDs.
 */
public final class FileTransfer implements AutoCloseable {
    public static final int CHUNK_SIZE = 32768;
    static final long BUSY_WINDOW_BYTES = 2L * CHUNK_SIZE;
    static final long IDLE_WINDOW_BYTES = 16L * CHUNK_SIZE;
    public static final long ACK_EVERY_BYTES = 4L * CHUNK_SIZE;
    public static final long MAX_FILE_SIZE = 4L * 1024 * 1024 * 1024;
    public static final int HEADER_SIZE = 24;
    private static final byte[] MAGIC = {'S', 'F', '0', '1'};
    private static final long RETRY_DELAY_MS = 15;
    private static final Set<String> RESERVED_NAMES = Set.of(
            "CON", "PRN", "AUX", "NUL",
            "COM1", "COM2", "COM3", "COM4", "COM5", "COM6", "COM7", "COM8", "COM9",
            "LPT1", "LPT2", "LPT3", "LPT4", "LPT5", "LPT6", "LPT7", "LPT8", "LPT9");

    public enum State { PENDING, ACTIVE, DONE, FAILED, CANCELLED }

    public static final class TransferItem {
        public final int id;
        public final String name;
        public final long size;
        public final long transferred;
        public final boolean outgoing;
        public final State state;
        public final String error;
        public final Uri savedUri;

        TransferItem(int id, String name, long size, long transferred,
                     boolean outgoing, State state, String error, Uri savedUri) {
            this.id = id;
            this.name = name;
            this.size = size;
            this.transferred = transferred;
            this.outgoing = outgoing;
            this.state = state;
            this.error = error == null ? "" : error;
            this.savedUri = savedUri;
        }
    }

    public static final class ChunkHeader {
        public final int id;
        public final long offset;
        public final int length;
        public final int flags;

        ChunkHeader(int id, long offset, int length, int flags) {
            this.id = id;
            this.offset = offset;
            this.length = length;
            this.flags = flags;
        }
    }

    public static final class DecodedChunk {
        public final ChunkHeader header;
        public final byte[] payload;

        DecodedChunk(ChunkHeader header, byte[] payload) {
            this.header = header;
            this.payload = payload;
        }
    }

    public interface Sender {
        /** Return 0 on success, -1 on backpressure (retry), or < -1 on fatal error. */
        int send(boolean feedback, byte[] bytes);
    }

    public interface Callbacks {
        void onChanged(List<TransferItem> items);
        void onReceived(String name, Uri uri);
    }

    private final Context context;
    private final Sender sender;
    private final Callbacks callbacks;
    private final ScheduledThreadPoolExecutor io =
            new ScheduledThreadPoolExecutor(1, r -> new Thread(r, "Sailframe-FileIO"));
    private final AtomicBoolean closed = new AtomicBoolean();
    private final Deque<Uri> pendingUris = new ArrayDeque<>();
    private final Map<Integer, TransferItem> history = new LinkedHashMap<>();
    private final Map<Integer, Incoming> incoming = new LinkedHashMap<>();
    private Outgoing outgoing;
    private int nextId = 2; // Even IDs on Android; Windows host uses odd IDs.
    private ScheduledFuture<?> pumpTask;
    private long lastNotifyMs;
    private volatile boolean mediaBusy;

    private static final class Outgoing {
        final int id;
        final String name;
        final long size;
        final InputStream in;
        final MessageDigest sha;
        boolean accepted;
        boolean completeSent;
        long sentOffset;
        long ackOffset;
        byte[] stagedFrame;
        int stagedBytes;

        Outgoing(int id, String name, long size, InputStream in, MessageDigest sha) {
            this.id = id;
            this.name = name;
            this.size = size;
            this.in = in;
            this.sha = sha;
        }

        void closeQuietly() {
            try { in.close(); } catch (IOException ignored) {}
        }
    }

    private static final class Incoming {
        final int id;
        final String name;
        final long size;
        final OutputStream out;
        final MessageDigest sha;
        final Uri mediaUri;
        final File partFile;
        final File targetDir;
        long received;
        long lastAcked;

        Incoming(int id, String name, long size, OutputStream out, MessageDigest sha,
                 Uri mediaUri, File partFile, File targetDir) {
            this.id = id;
            this.name = name;
            this.size = size;
            this.out = out;
            this.sha = sha;
            this.mediaUri = mediaUri;
            this.partFile = partFile;
            this.targetDir = targetDir;
        }

        void closeQuietly() {
            try { out.close(); } catch (IOException ignored) {}
        }
    }

    public FileTransfer(Context context, Sender sender, Callbacks callbacks) {
        this.context = context.getApplicationContext();
        this.sender = sender;
        this.callbacks = callbacks;
        io.setRemoveOnCancelPolicy(true);
    }

    public static String sanitizeFilename(String name) {
        if (name == null) return "file.bin";
        int cut = Math.max(name.lastIndexOf('/'), name.lastIndexOf('\\'));
        String raw = cut >= 0 ? name.substring(cut + 1) : name;
        StringBuilder clean = new StringBuilder(raw.length());
        for (int i = 0; i < raw.length(); i++) {
            char ch = raw.charAt(i);
            if (ch < 0x20 || ch == 0x7f || "<>:\"/\\|?*".indexOf(ch) >= 0) {
                clean.append('_');
            } else {
                clean.append(ch);
            }
        }
        int start = 0, end = clean.length();
        while (start < end && (clean.charAt(start) == ' ' || clean.charAt(start) == '.')) start++;
        while (end > start && (clean.charAt(end - 1) == ' ' || clean.charAt(end - 1) == '.')) end--;
        String out = clean.substring(start, end);
        if (out.isEmpty()) return "file.bin";
        if (out.length() > 180) {
            int dot = out.lastIndexOf('.');
            if (dot >= 0 && out.length() - dot <= 16) {
                String ext = out.substring(dot);
                out = out.substring(0, 180 - ext.length()) + ext;
            } else {
                out = out.substring(0, 180);
            }
        }
        int dot = out.indexOf('.');
        String stem = (dot >= 0 ? out.substring(0, dot) : out).toUpperCase(Locale.ROOT);
        if (RESERVED_NAMES.contains(stem)) out = "_" + out;
        return out;
    }

    public static byte[] encodeChunk(int id, long offset, byte[] data, int len) {
        byte[] frame = new byte[HEADER_SIZE + len];
        System.arraycopy(MAGIC, 0, frame, 0, 4);
        writeU32Le(frame, 4, id);
        writeU64Le(frame, 8, offset);
        writeU32Le(frame, 16, len);
        writeU32Le(frame, 20, 0);
        if (len > 0) System.arraycopy(data, 0, frame, HEADER_SIZE, len);
        return frame;
    }

    public static DecodedChunk decodeChunk(byte[] frame) {
        if (frame == null || frame.length < HEADER_SIZE) return null;
        for (int i = 0; i < 4; i++) {
            if (frame[i] != MAGIC[i]) return null;
        }
        int id = readU32Le(frame, 4);
        long offset = readU64Le(frame, 8);
        int len = readU32Le(frame, 16);
        int flags = readU32Le(frame, 20);
        if (id == 0 || offset < 0 || len < 0 || len > CHUNK_SIZE || frame.length != HEADER_SIZE + len) {
            return null;
        }
        byte[] payload = Arrays.copyOfRange(frame, HEADER_SIZE, HEADER_SIZE + len);
        return new DecodedChunk(new ChunkHeader(id, offset, len, flags), payload);
    }

    private static void writeU32Le(byte[] dst, int off, int v) {
        dst[off] = (byte) (v & 0xff);
        dst[off + 1] = (byte) ((v >>> 8) & 0xff);
        dst[off + 2] = (byte) ((v >>> 16) & 0xff);
        dst[off + 3] = (byte) ((v >>> 24) & 0xff);
    }

    private static void writeU64Le(byte[] dst, int off, long v) {
        for (int i = 0; i < 8; i++) dst[off + i] = (byte) ((v >>> (i * 8)) & 0xff);
    }

    private static int readU32Le(byte[] src, int off) {
        return (src[off] & 0xff)
                | ((src[off + 1] & 0xff) << 8)
                | ((src[off + 2] & 0xff) << 16)
                | ((src[off + 3] & 0xff) << 24);
    }

    private static long readU64Le(byte[] src, int off) {
        long v = 0;
        for (int i = 0; i < 8; i++) v |= ((long) (src[off + i] & 0xff)) << (i * 8);
        return v;
    }

    private static String toHex(byte[] bytes) {
        char[] hex = "0123456789abcdef".toCharArray();
        char[] out = new char[bytes.length * 2];
        for (int i = 0; i < bytes.length; i++) {
            int b = bytes[i] & 0xff;
            out[i * 2] = hex[b >>> 4];
            out[i * 2 + 1] = hex[b & 0x0f];
        }
        return new String(out);
    }

    public void setMediaPressure(boolean busy) {
        mediaBusy = busy;
    }

    long activeWindowBytes() {
        return mediaBusy ? BUSY_WINDOW_BYTES : IDLE_WINDOW_BYTES;
    }

    public void enqueueSend(Uri uri) {
        if (uri == null || closed.get()) return;
        io.execute(() -> {
            if (closed.get()) return;
            pendingUris.addLast(uri);
            if (outgoing == null) startNextOutgoing();
        });
    }

    public void onData(byte[] bytes) {
        if (bytes == null || closed.get()) return;
        io.execute(() -> handleData(bytes));
    }

    public void onFeedback(byte[] bytes) {
        if (bytes == null || closed.get()) return;
        io.execute(() -> handleFeedback(bytes));
    }

    public void cancel(int id) {
        if (closed.get()) return;
        io.execute(() -> {
            if (outgoing != null && outgoing.id == id) {
                sendCancel(id, "user");
                finishOutgoing(id, State.CANCELLED, "已取消");
                return;
            }
            if (incoming.containsKey(id)) {
                sendCancel(id, "user");
                abortIncoming(id, State.CANCELLED, "已取消");
            }
        });
    }

    public List<TransferItem> snapshot() {
        synchronized (history) {
            return Collections.unmodifiableList(new ArrayList<>(history.values()));
        }
    }

    private void putItem(TransferItem item, boolean forceNotify) {
        synchronized (history) {
            history.put(item.id, item);
            while (history.size() > 24) {
                Integer oldest = null;
                for (Map.Entry<Integer, TransferItem> e : history.entrySet()) {
                    State st = e.getValue().state;
                    if (st == State.DONE || st == State.FAILED || st == State.CANCELLED) {
                        oldest = e.getKey();
                        break;
                    }
                }
                if (oldest == null) break;
                history.remove(oldest);
            }
        }
        long now = System.currentTimeMillis();
        if (forceNotify || now - lastNotifyMs >= 120) {
            lastNotifyMs = now;
            callbacks.onChanged(snapshot());
        }
    }

    private void sendJson(JSONObject obj) {
        sender.send(true, obj.toString().getBytes(StandardCharsets.UTF_8));
    }

    private void sendCancel(int id, String reason) {
        try {
            sendJson(new JSONObject().put("type", "file_cancel").put("id", id).put("reason", reason));
        } catch (JSONException ignored) {}
    }

    private void startNextOutgoing() {
        while (outgoing == null && !pendingUris.isEmpty() && !closed.get()) {
            Uri uri = pendingUris.removeFirst();
            ContentResolver cr = context.getContentResolver();
            String displayName = "file.bin";
            long size = -1;
            try (Cursor c = cr.query(uri, new String[]{OpenableColumns.DISPLAY_NAME, OpenableColumns.SIZE},
                    null, null, null)) {
                if (c != null && c.moveToFirst()) {
                    int nameIdx = c.getColumnIndex(OpenableColumns.DISPLAY_NAME);
                    int sizeIdx = c.getColumnIndex(OpenableColumns.SIZE);
                    if (nameIdx >= 0 && !c.isNull(nameIdx)) displayName = c.getString(nameIdx);
                    if (sizeIdx >= 0 && !c.isNull(sizeIdx)) size = c.getLong(sizeIdx);
                }
            } catch (RuntimeException ignored) {}
            if (size < 0 || size > MAX_FILE_SIZE) continue;
            try {
                InputStream in = cr.openInputStream(uri);
                if (in == null) continue;
                MessageDigest sha = MessageDigest.getInstance("SHA-256");
                int id = nextId;
                nextId += 2;
                String safeName = sanitizeFilename(displayName);
                outgoing = new Outgoing(id, safeName, size, in, sha);
                putItem(new TransferItem(id, safeName, size, 0, true, State.PENDING, "", uri), true);
                sendJson(new JSONObject()
                        .put("type", "file_offer")
                        .put("id", id)
                        .put("name", safeName)
                        .put("size", size)
                        .put("chunk", CHUNK_SIZE));
            } catch (Exception ignored) {
                continue;
            }
        }
    }

    private void schedulePump(long delayMs) {
        if (closed.get() || outgoing == null || !outgoing.accepted || outgoing.completeSent) return;
        if (pumpTask != null && !pumpTask.isDone()) return;
        pumpTask = io.schedule(this::pumpSend, delayMs, TimeUnit.MILLISECONDS);
    }

    private void pumpSend() {
        pumpTask = null;
        if (closed.get() || outgoing == null || !outgoing.accepted || outgoing.completeSent) return;
        Outgoing out = outgoing;
        byte[] buf = new byte[CHUNK_SIZE];
        int maxChunks = mediaBusy ? 1 : 6;
        long windowBytes = activeWindowBytes();
        int sentThisTick = 0;
        while (sentThisTick < maxChunks && !closed.get()) {
            if (out.stagedFrame != null) {
                int rc = sender.send(false, out.stagedFrame);
                if (rc == -1) {
                    schedulePump(RETRY_DELAY_MS);
                    return;
                }
                if (rc < -1) {
                    finishOutgoing(out.id, State.FAILED, "连接已中断");
                    return;
                }
                out.sentOffset += out.stagedBytes;
                out.stagedFrame = null;
                out.stagedBytes = 0;
                sentThisTick++;
                putItem(new TransferItem(out.id, out.name, out.size, out.sentOffset,
                        true, State.ACTIVE, "", null), false);
                continue;
            }
            if (out.sentOffset >= out.size) {
                String digest = toHex(out.sha.digest());
                try {
                    sendJson(new JSONObject().put("type", "file_complete")
                            .put("id", out.id).put("sha256", digest));
                } catch (JSONException ignored) {}
                out.completeSent = true;
                putItem(new TransferItem(out.id, out.name, out.size, out.sentOffset,
                        true, State.ACTIVE, "", null), true);
                return;
            }
            if (out.sentOffset - out.ackOffset >= windowBytes) {
                return;
            }
            int want = (int) Math.min(CHUNK_SIZE, out.size - out.sentOffset);
            int read;
            try {
                read = out.in.read(buf, 0, want);
            } catch (IOException e) {
                sendCancel(out.id, "read_error");
                finishOutgoing(out.id, State.FAILED, "读取文件失败");
                return;
            }
            if (read <= 0) {
                sendCancel(out.id, "read_eof");
                finishOutgoing(out.id, State.FAILED, "读取文件失败");
                return;
            }
            out.sha.update(buf, 0, read);
            out.stagedFrame = encodeChunk(out.id, out.sentOffset, buf, read);
            out.stagedBytes = read;
        }
        if (!out.completeSent && out.sentOffset - out.ackOffset < windowBytes) {
            schedulePump(mediaBusy ? 6 : 1);
        }
    }

    private void finishOutgoing(int id, State state, String error) {
        if (outgoing == null || outgoing.id != id) return;
        Outgoing done = outgoing;
        outgoing = null;
        if (pumpTask != null) {
            pumpTask.cancel(false);
            pumpTask = null;
        }
        done.closeQuietly();
        putItem(new TransferItem(done.id, done.name, done.size, done.sentOffset,
                true, state, error, null), true);
        startNextOutgoing();
    }

    private Incoming createIncoming(int id, String safeName, long size) throws Exception {
        MessageDigest sha = MessageDigest.getInstance("SHA-256");
        if (Build.VERSION.SDK_INT >= Build.VERSION_CODES.Q) {
            ContentResolver cr = context.getContentResolver();
            ContentValues cv = new ContentValues();
            cv.put(MediaStore.Downloads.DISPLAY_NAME, safeName);
            cv.put(MediaStore.Downloads.RELATIVE_PATH, Environment.DIRECTORY_DOWNLOADS + "/Sailframe");
            cv.put(MediaStore.Downloads.IS_PENDING, 1);
            Uri uri = cr.insert(MediaStore.Downloads.EXTERNAL_CONTENT_URI, cv);
            if (uri == null) throw new IOException("MediaStore insert failed");
            OutputStream out = cr.openOutputStream(uri);
            if (out == null) {
                cr.delete(uri, null, null);
                throw new IOException("Open output failed");
            }
            return new Incoming(id, safeName, size, out, sha, uri, null, null);
        }
        File base = Environment.getExternalStoragePublicDirectory(Environment.DIRECTORY_DOWNLOADS);
        File dir = new File(base, "Sailframe");
        if (!dir.exists() && !dir.mkdirs()) {
            File fallback = context.getExternalFilesDir(Environment.DIRECTORY_DOWNLOADS);
            dir = new File(fallback != null ? fallback : context.getFilesDir(), "Sailframe");
            if (!dir.exists() && !dir.mkdirs()) throw new IOException("Cannot create download dir");
        }
        File part = new File(dir, safeName + "." + id + ".part");
        return new Incoming(id, safeName, size, new FileOutputStream(part), sha, null, part, dir);
    }

    private void abortIncoming(int id, State state, String error) {
        Incoming in = incoming.remove(id);
        if (in == null) return;
        in.closeQuietly();
        if (in.mediaUri != null) {
            try { context.getContentResolver().delete(in.mediaUri, null, null); }
            catch (RuntimeException ignored) {}
        }
        if (in.partFile != null) in.partFile.delete();
        putItem(new TransferItem(in.id, in.name, in.size, in.received,
                false, state, error, null), true);
    }

    private void handleData(byte[] bytes) {
        DecodedChunk chunk = decodeChunk(bytes);
        if (chunk == null) return;
        Incoming in = incoming.get(chunk.header.id);
        if (in == null) return;
        if (chunk.header.offset != in.received || in.received + chunk.payload.length > in.size) {
            sendCancel(in.id, "offset_mismatch");
            abortIncoming(in.id, State.FAILED, "数据校验失败");
            return;
        }
        try {
            if (chunk.payload.length > 0) {
                in.out.write(chunk.payload);
                in.sha.update(chunk.payload);
                in.received += chunk.payload.length;
            }
        } catch (IOException e) {
            sendCancel(in.id, "write_error");
            abortIncoming(in.id, State.FAILED, "写入存储失败");
            return;
        }
        if (in.received - in.lastAcked >= ACK_EVERY_BYTES || in.received == in.size) {
            in.lastAcked = in.received;
            try {
                sendJson(new JSONObject().put("type", "file_ack")
                        .put("id", in.id).put("offset", in.received));
            } catch (JSONException ignored) {}
        }
        putItem(new TransferItem(in.id, in.name, in.size, in.received,
                false, State.ACTIVE, "", null), false);
    }

    private void handleFeedback(byte[] bytes) {
        JSONObject msg;
        try {
            msg = new JSONObject(new String(bytes, StandardCharsets.UTF_8));
        } catch (JSONException e) {
            return;
        }
        String type = msg.optString("type");
        int id = msg.optInt("id", 0);
        if (id == 0) return;
        try {
            switch (type) {
                case "file_offer" -> {
                    String name = sanitizeFilename(msg.optString("name", "file.bin"));
                    long size = msg.optLong("size", -1);
                    if (size < 0 || size > MAX_FILE_SIZE || incoming.size() >= 8) {
                        sendCancel(id, "rejected");
                        return;
                    }
                    try {
                        Incoming in = createIncoming(id, name, size);
                        incoming.put(id, in);
                        putItem(new TransferItem(id, name, size, 0, false, State.ACTIVE, "", null), true);
                        sendJson(new JSONObject().put("type", "file_accept").put("id", id));
                    } catch (Exception e) {
                        sendCancel(id, "open_error");
                    }
                }
                case "file_complete" -> {
                    Incoming in = incoming.remove(id);
                    if (in == null) return;
                    in.closeQuietly();
                    String expected = msg.optString("sha256", "");
                    String actual = toHex(in.sha.digest());
                    if (in.received != in.size || (!expected.isEmpty() && !expected.equalsIgnoreCase(actual))) {
                        if (in.mediaUri != null) {
                            try { context.getContentResolver().delete(in.mediaUri, null, null); }
                            catch (RuntimeException ignored) {}
                        }
                        if (in.partFile != null) in.partFile.delete();
                        sendJson(new JSONObject().put("type", "file_done").put("id", id)
                                .put("ok", false).put("saved_name", "").put("error", "checksum_mismatch"));
                        putItem(new TransferItem(in.id, in.name, in.size, in.received,
                                false, State.FAILED, "校验失败", null), true);
                        return;
                    }
                    Uri finalUri = in.mediaUri;
                    String savedName = in.name;
                    if (Build.VERSION.SDK_INT >= Build.VERSION_CODES.Q && in.mediaUri != null) {
                        ContentValues done = new ContentValues();
                        done.put(MediaStore.Downloads.IS_PENDING, 0);
                        context.getContentResolver().update(in.mediaUri, done, null, null);
                    } else if (in.partFile != null && in.targetDir != null) {
                        File target = uniqueTargetFile(in.targetDir, in.name);
                        if (!in.partFile.renameTo(target)) {
                            in.partFile.delete();
                            sendJson(new JSONObject().put("type", "file_done").put("id", id)
                                    .put("ok", false).put("saved_name", "").put("error", "rename_failed"));
                            putItem(new TransferItem(in.id, in.name, in.size, in.received,
                                    false, State.FAILED, "保存失败", null), true);
                            return;
                        }
                        savedName = target.getName();
                        finalUri = Uri.fromFile(target);
                    }
                    sendJson(new JSONObject().put("type", "file_done").put("id", id)
                            .put("ok", true).put("saved_name", savedName).put("error", ""));
                    putItem(new TransferItem(in.id, savedName, in.size, in.received,
                            false, State.DONE, "", finalUri), true);
                    callbacks.onReceived(savedName, finalUri);
                }
                case "file_accept" -> {
                    if (outgoing != null && outgoing.id == id) {
                        outgoing.accepted = true;
                        putItem(new TransferItem(outgoing.id, outgoing.name, outgoing.size, 0,
                                true, State.ACTIVE, "", null), true);
                        pumpSend();
                    }
                }
                case "file_ack" -> {
                    if (outgoing != null && outgoing.id == id) {
                        long offset = msg.optLong("offset", -1);
                        if (offset > outgoing.ackOffset && offset <= outgoing.sentOffset) {
                            outgoing.ackOffset = offset;
                            schedulePump(0);
                        }
                    }
                }
                case "file_done" -> {
                    if (outgoing != null && outgoing.id == id) {
                        boolean ok = msg.optBoolean("ok", false);
                        String err = msg.optString("error", "");
                        finishOutgoing(id, ok ? State.DONE : State.FAILED, ok ? "" : err);
                    }
                }
                case "file_cancel" -> {
                    if (incoming.containsKey(id)) {
                        abortIncoming(id, State.CANCELLED, "对方已取消");
                    } else if (outgoing != null && outgoing.id == id) {
                        finishOutgoing(id, State.CANCELLED, "对方已取消");
                    }
                }
            }
        } catch (JSONException ignored) {}
    }

    private static File uniqueTargetFile(File dir, String name) {
        File candidate = new File(dir, name);
        if (!candidate.exists()) return candidate;
        int dot = name.lastIndexOf('.');
        String stem = dot > 0 ? name.substring(0, dot) : name;
        String ext = dot > 0 ? name.substring(dot) : "";
        for (int i = 1; i < 10000; i++) {
            candidate = new File(dir, stem + " (" + i + ")" + ext);
            if (!candidate.exists()) return candidate;
        }
        return new File(dir, stem + "_" + System.currentTimeMillis() + ext);
    }

    @Override public void close() {
        if (!closed.compareAndSet(false, true)) return;
        io.execute(() -> {
            if (pumpTask != null) {
                pumpTask.cancel(false);
                pumpTask = null;
            }
            pendingUris.clear();
            if (outgoing != null) {
                outgoing.closeQuietly();
                outgoing = null;
            }
            for (Integer id : new ArrayList<>(incoming.keySet())) {
                abortIncoming(id, State.CANCELLED, "");
            }
        });
        io.shutdown();
    }
}
