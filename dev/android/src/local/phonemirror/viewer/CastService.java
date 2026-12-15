package local.phonemirror.viewer;

import android.app.*;
import android.content.Intent;
import android.content.pm.ServiceInfo;
import android.graphics.Rect;
import android.hardware.display.DisplayManager;
import android.hardware.display.VirtualDisplay;
import android.media.MediaCodec;
import android.media.MediaCodecList;
import android.media.MediaFormat;
import android.media.MediaCodecInfo;
import android.media.projection.MediaProjection;
import android.media.projection.MediaProjectionManager;
import android.os.Handler;
import android.os.IBinder;
import android.os.Looper;
import android.os.SystemClock;
import android.util.Log;
import android.util.Size;
import android.view.Surface;
import android.view.WindowManager;

import java.io.DataOutputStream;
import java.io.IOException;
import java.net.Socket;
import java.nio.ByteBuffer;
import java.util.concurrent.atomic.AtomicReference;

public final class CastService extends Service {
    static volatile String status = "等待连接";
    static volatile boolean active;
    private final Handler main = new Handler(Looper.getMainLooper());
    private volatile boolean stopping;
    private volatile Size captureSize;
    private volatile Socket socket;

    @Override public IBinder onBind(Intent intent) { return null; }

    @Override public int onStartCommand(Intent intent, int flags, int id) {
        if (intent == null) return START_NOT_STICKY;
        if ("stop".equals(intent.getAction())) {
            stopSelf();
            return START_NOT_STICKY;
        }
        if (active) return START_NOT_STICKY;
        NotificationManager notifications = getSystemService(NotificationManager.class);
        notifications.createNotificationChannel(new NotificationChannel("cast", "手机投屏", NotificationManager.IMPORTANCE_LOW));
        PendingIntent stop = PendingIntent.getService(this, 1, new Intent(this, CastService.class).setAction("stop"),
                PendingIntent.FLAG_IMMUTABLE);
        Notification notification = new Notification.Builder(this, "cast")
                .setSmallIcon(android.R.drawable.ic_menu_camera).setContentTitle("正在投屏")
                .setContentText("手机画面正在共享给电脑").setOngoing(true)
                .addAction(new Notification.Action.Builder(null, "停止投屏", stop).build()).build();
        startForeground(1, notification, ServiceInfo.FOREGROUND_SERVICE_TYPE_MEDIA_PROJECTION);
        active = true;
        status = "正在连接电脑…";
        Intent consent = intent.getParcelableExtra("consent", Intent.class);
        Rect screen = getSystemService(WindowManager.class).getMaximumWindowMetrics().getBounds();
        captureSize = new Size(screen.width(), screen.height());
        int density = getResources().getDisplayMetrics().densityDpi;
        new Thread(() -> cast(intent, consent, density, id), "cast").start();
        return START_NOT_STICKY;
    }

    private void cast(Intent intent, Intent consent, int density, int id) {
        MediaProjection projection = null;
        VirtualDisplay display = null;
        Encoder encoder = null;
        MediaProjection.Callback callback = new MediaProjection.Callback() {
            @Override public void onStop() { stopSelf(id); }
            @Override public void onCapturedContentResize(int width, int height) {
                captureSize = new Size(width, height);
            }
        };
        try (Socket connection = new Socket()) {
            socket = connection;
            if (stopping) return;
            try (CastWire.Session session = CastWire.connect(connection, intent.getStringExtra("target"),
                    intent.getStringExtra("pairing"))) {
                if (stopping) return;
                session.announceQuality();
                AtomicReference<CastWire.Quality> pending = new AtomicReference<>();
                new Thread(() -> readQuality(session, pending), "cast-quality").start();
                DataOutputStream output = session.output();
                projection = getSystemService(MediaProjectionManager.class).getMediaProjection(Activity.RESULT_OK, consent);
                projection.registerCallback(callback, main);
                CastWire.Quality quality = CastWire.Quality.DEFAULT;
                Size size = videoSize(captureSize, quality.edge());
                encoder = new Encoder(size, quality, false);
                display = projection.createVirtualDisplay("Phone Mirror", size.getWidth(), size.getHeight(), density,
                        DisplayManager.VIRTUAL_DISPLAY_FLAG_AUTO_MIRROR, encoder.surface, null, null);
                if (display == null) throw new IOException("虚拟屏幕创建失败，请重新授权后重试。");
                status = "正在投屏";
                long keepaliveAt = SystemClock.elapsedRealtime() + 1000;
                while (!stopping) {
                    CastWire.Quality command = pending.getAndSet(null);
                    CastWire.Quality desired = command == null || !command.supportedRange() ? quality : command;
                    Size source = captureSize;
                    Size requested = videoSize(source, desired.edge());
                    long result = command != null && command.supportedRange()
                            ? CastWire.QUALITY_OK : CastWire.QUALITY_REJECTED;
                    boolean retryHevc = result == CastWire.QUALITY_OK && desired.preferHevc() && !encoder.hevc;
                    if (!requested.equals(size) || !desired.sameEncoding(quality) || retryHevc) {
                        display.setSurface(null);
                        encoder.close();
                        encoder = null;
                        try {
                            try {
                                encoder = openEncoder(requested, desired);
                                quality = desired;
                            } catch (IOException | RuntimeException error) {
                                CastWire.Quality baseline = desired.defaultFrameRate();
                                if (baseline == desired) throw error;
                                Log.i("PhoneMirrorCast", "Requested frame rate unavailable; trying default frame rate", error);
                                encoder = openEncoder(requested, baseline);
                                quality = baseline;
                                result = CastWire.QUALITY_FPS_FALLBACK;
                            }
                        } catch (IOException | RuntimeException error) {
                            if (!quality.preferHevc() && (command == null || desired.sameEncoding(quality))) throw error;
                            Log.i("PhoneMirrorCast", "Requested encoder settings unavailable; keeping previous quality", error);
                            result = CastWire.QUALITY_REJECTED;
                            if (quality.preferHevc() && (desired.sameEncoding(quality) || command == null)) {
                                quality = CastWire.Quality.DEFAULT;
                            }
                            requested = videoSize(source, quality.edge());
                            encoder = openEncoder(requested, quality);
                        }
                        if (!requested.equals(size)) {
                            display.resize(requested.getWidth(), requested.getHeight(), density);
                        }
                        display.setSurface(encoder.surface);
                        size = requested;
                    }
                    if (result == CastWire.QUALITY_OK && desired.preferHevc() && !encoder.hevc) {
                        result = CastWire.QUALITY_FALLBACK;
                    }
                    if (command != null) session.ackQuality(command, result);
                    encoder.sendNext(output);
                    long now = SystemClock.elapsedRealtime();
                    if (now >= keepaliveAt) {
                        CastWire.keepalive(output);
                        keepaliveAt = now + 1000;
                    }
                }
            }
        } catch (Exception error) {
            if (!stopping) {
                Log.w("PhoneMirrorCast", "Casting failed", error);
                status = error instanceof CastWire.ConnectionError ? error.getMessage()
                        : "投屏中断。请检查电脑接收端后重试。";
            }
        } finally {
            try {
                if (display != null) display.release();
                if (encoder != null) encoder.close();
                if (projection != null) {
                    projection.unregisterCallback(callback);
                    projection.stop();
                }
            } finally {
                socket = null;
                main.post(() -> stopSelf(id));
            }
        }
    }

    private void readQuality(CastWire.Session session, AtomicReference<CastWire.Quality> pending) {
        try {
            while (!stopping) pending.set(session.readQuality());
        } catch (IOException ignored) {
            // An older receiver sends no commands. Closing the cast socket unblocks this reader.
        }
    }

    private static Size videoSize(Size source, int edge) {
        float scale = Math.min(1, (float) edge / Math.max(source.getWidth(), source.getHeight()));
        return new Size(Math.max(2, Math.round(source.getWidth() * scale) & ~1),
                Math.max(2, Math.round(source.getHeight() * scale) & ~1));
    }

    private static Encoder openEncoder(Size size, CastWire.Quality quality) throws IOException {
        if (quality.preferHevc()) {
            try {
                return new Encoder(size, quality, true);
            } catch (IOException | RuntimeException error) {
                Log.i("PhoneMirrorCast", "HEVC unavailable for requested quality; trying AVC", error);
            }
        }
        return new Encoder(size, quality, false);
    }

    @Override public void onDestroy() {
        stopping = true;
        Socket connection = socket;
        if (connection != null) {
            try { connection.close(); } catch (IOException ignored) { }
        }
        active = false;
        if (status.equals("正在投屏") || status.equals("正在连接电脑…")) status = "投屏已停止";
        super.onDestroy();
    }

    private static final class Encoder implements AutoCloseable {
        private final MediaCodec codec;
        private final MediaCodec.BufferInfo info = new MediaCodec.BufferInfo();
        final Surface surface;
        final boolean hevc;
        private boolean sentConfig;

        Encoder(Size size, CastWire.Quality quality, boolean hevc) throws IOException {
            this.hevc = hevc;
            String mime = hevc ? MediaFormat.MIMETYPE_VIDEO_HEVC : MediaFormat.MIMETYPE_VIDEO_AVC;
            MediaFormat format = MediaFormat.createVideoFormat(mime, size.getWidth(), size.getHeight());
            format.setInteger(MediaFormat.KEY_COLOR_FORMAT, MediaCodecInfo.CodecCapabilities.COLOR_FormatSurface);
            format.setInteger(MediaFormat.KEY_BIT_RATE, quality.bitrate());
            format.setInteger(MediaFormat.KEY_FRAME_RATE, quality.fps());
            format.setFloat(MediaFormat.KEY_MAX_FPS_TO_ENCODER, quality.fps());
            format.setInteger(MediaFormat.KEY_I_FRAME_INTERVAL, 1);
            format.setInteger(MediaFormat.KEY_MAX_B_FRAMES, 0);
            String name = new MediaCodecList(MediaCodecList.REGULAR_CODECS).findEncoderForFormat(format);
            if (name == null) throw new IOException("Encoder unavailable: " + mime);
            codec = MediaCodec.createByCodecName(name);
            Surface input = null;
            try {
                codec.configure(format, null, null, MediaCodec.CONFIGURE_FLAG_ENCODE);
                input = codec.createInputSurface();
                codec.start();
            } catch (RuntimeException error) {
                if (input != null) input.release();
                codec.release();
                throw error;
            }
            surface = input;
        }

        void sendNext(DataOutputStream output) throws IOException {
            int index = codec.dequeueOutputBuffer(info, 10_000);
            if (index == MediaCodec.INFO_OUTPUT_FORMAT_CHANGED) {
                MediaFormat format = codec.getOutputFormat();
                ByteBuffer first = format.getByteBuffer("csd-0"), second = format.getByteBuffer("csd-1");
                // HEVC carries VPS, SPS and PPS together in csd-0; AVC has two buffers.
                if (first != null && (hevc || second != null)) {
                    int firstLength = first.remaining();
                    byte[] config = new byte[firstLength + (second == null ? 0 : second.remaining())];
                    first.duplicate().get(config, 0, firstLength);
                    if (second != null) second.duplicate().get(config, firstLength, second.remaining());
                    if (config.length > 0) sendConfig(output, config);
                }
            } else if (index >= 0) {
                try {
                    boolean config = (info.flags & MediaCodec.BUFFER_FLAG_CODEC_CONFIG) != 0;
                    if (info.size == 0 || (config && (sentConfig || !hevc))) return;
                    ByteBuffer buffer = codec.getOutputBuffer(index);
                    buffer.position(info.offset);
                    buffer.limit(info.offset + info.size);
                    byte[] data = new byte[info.size];
                    buffer.get(data);
                    if (config) {
                        sendConfig(output, data);
                    } else {
                        int type = (info.flags & MediaCodec.BUFFER_FLAG_KEY_FRAME) != 0 ? 2 : 3;
                        CastWire.packet(output, type, info.presentationTimeUs, data);
                    }
                } finally {
                    codec.releaseOutputBuffer(index, false);
                }
            }
        }

        private void sendConfig(DataOutputStream output, byte[] config) throws IOException {
            CastWire.packet(output, 1, hevc ? CastWire.HEVC_CONFIG : 0, config);
            sentConfig = true;
        }

        @Override public void close() {
            try { codec.release(); } finally { surface.release(); }
        }
    }
}
