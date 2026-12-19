package local.phonemirror.cursor;

import android.app.*;
import android.content.*;
import android.graphics.*;
import android.hardware.display.DisplayManager;
import android.hardware.usb.*;
import android.os.*;
import android.provider.Settings;
import android.view.*;
import java.util.concurrent.ThreadLocalRandom;
import java.util.concurrent.atomic.AtomicReference;

public final class CursorService extends Service {
    static volatile String status = "等待启动";
    static final String ENABLED = "usbEnabled";
    private static final String GRANT = "local.phonemirror.cursor.RECONNECT";
    private final Handler main = new Handler(Looper.getMainLooper());
    private final CursorSpeed speed = new CursorSpeed();
    private final HandlerThread io = new HandlerThread("cursor-usb");
    private Handler worker;
    private UsbManager manager;
    private WindowManager window;
    private CursorView cursorView;
    private Link link;
    private boolean registered, stopping, awake;
    private int requestedDevice = -1, backoff = 1;
    private long lastVisible;
    private final Runnable reconnect = this::connect;
    private final Runnable heartbeat = this::sendScreen;

    private final BroadcastReceiver events = new BroadcastReceiver() {
        @Override public void onReceive(Context context, Intent intent) {
            if (stopping) return;
            String action = intent.getAction();
            if (UsbManager.ACTION_USB_DEVICE_DETACHED.equals(action)) {
                UsbDevice removed = intent.getParcelableExtra(UsbManager.EXTRA_DEVICE, UsbDevice.class);
                if (removed != null && link != null && removed.getDeviceId() != link.board.device().getDeviceId()) return;
                requestedDevice = -1;
                disconnect();
            }
            if (Intent.ACTION_SCREEN_OFF.equals(action)) {
                awake = false;
                disconnect();
                main.removeCallbacks(reconnect);
                status = "熄屏待机，亮屏后自动连接。";
                return;
            }
            awake = getSystemService(PowerManager.class).isInteractive();
            if (awake && link == null) retryIn(0);
        }
    };

    @Override public IBinder onBind(Intent intent) { return null; }

    @Override public int onStartCommand(Intent intent, int flags, int id) {
        SharedPreferences prefs = getSharedPreferences(CursorSpeed.PREFS, MODE_PRIVATE);
        if ((intent != null && "stop".equals(intent.getAction())) || !prefs.getBoolean(ENABLED, false)) {
            finish("光标服务已停止。");
            return START_NOT_STICKY;
        }
        if (registered) {
            requestedDevice = -1;
            if (link == null) retryIn(0);
            return START_STICKY;
        }
        manager = getSystemService(UsbManager.class);
        try {
            startNotification();
        } catch (SecurityException | IllegalStateException denied) {
            status = "无法恢复 USB 权限，请连接板 2 后重新启动光标服务。";
            stopSelf();
            return START_NOT_STICKY;
        }
        if (!Settings.canDrawOverlays(this) || !addOverlay()) {
            finish("请先允许悬浮窗权限，再启动光标服务。");
            return START_NOT_STICKY;
        }
        io.start();
        worker = new Handler(io.getLooper());
        IntentFilter filter = new IntentFilter(GRANT);
        filter.addAction(UsbManager.ACTION_USB_DEVICE_ATTACHED);
        filter.addAction(UsbManager.ACTION_USB_DEVICE_DETACHED);
        filter.addAction(Intent.ACTION_SCREEN_ON);
        filter.addAction(Intent.ACTION_USER_PRESENT);
        filter.addAction(Intent.ACTION_SCREEN_OFF);
        registerReceiver(events, filter, RECEIVER_NOT_EXPORTED);
        registered = true;
        awake = getSystemService(PowerManager.class).isInteractive();
        connect();
        return START_STICKY;
    }

    private void startNotification() {
        NotificationManager nm = getSystemService(NotificationManager.class);
        CharSequence name = getApplicationInfo().loadLabel(getPackageManager());
        nm.createNotificationChannel(new NotificationChannel("cursor", name, NotificationManager.IMPORTANCE_LOW));
        PendingIntent stop = PendingIntent.getService(this, 7,
                new Intent(this, CursorService.class).setAction("stop"), PendingIntent.FLAG_IMMUTABLE);
        PendingIntent settings = PendingIntent.getActivity(this, 8,
                new Intent(this, MainActivity.class), PendingIntent.FLAG_IMMUTABLE);
        Notification notification = new Notification.Builder(this, "cursor")
                .setSmallIcon(android.R.drawable.ic_menu_compass)
                .setContentTitle(name).setContentIntent(settings)
                .setContentText("USB 光标服务运行中，按启停键切换（默认 End）")
                .setOngoing(true)
                .addAction(new Notification.Action.Builder(null, "停止", stop).build()).build();
        startForeground(7, notification, android.content.pm.ServiceInfo.FOREGROUND_SERVICE_TYPE_CONNECTED_DEVICE);
    }

    private boolean addOverlay() {
        window = getSystemService(WindowManager.class);
        cursorView = new CursorView();
        WindowManager.LayoutParams params = new WindowManager.LayoutParams(
                WindowManager.LayoutParams.MATCH_PARENT, WindowManager.LayoutParams.MATCH_PARENT,
                WindowManager.LayoutParams.TYPE_APPLICATION_OVERLAY,
                WindowManager.LayoutParams.FLAG_NOT_FOCUSABLE | WindowManager.LayoutParams.FLAG_NOT_TOUCHABLE |
                        WindowManager.LayoutParams.FLAG_LAYOUT_IN_SCREEN | WindowManager.LayoutParams.FLAG_HARDWARE_ACCELERATED,
                PixelFormat.TRANSLUCENT);
        params.gravity = Gravity.TOP | Gravity.LEFT;
        params.setFitInsetsTypes(0);
        params.layoutInDisplayCutoutMode = WindowManager.LayoutParams.LAYOUT_IN_DISPLAY_CUTOUT_MODE_ALWAYS;
        params.alpha = .78f;
        cursorView.setVisibility(View.INVISIBLE);
        try {
            window.addView(cursorView, params);
            return true;
        } catch (WindowManager.BadTokenException | SecurityException error) {
            cursorView = null;
            return false;
        }
    }

    private void retryIn(int seconds) {
        main.removeCallbacks(reconnect);
        if (awake && !stopping) main.postDelayed(reconnect, seconds * 1000L);
    }

    private void retry(String message) {
        status = message;
        retryIn(backoff);
        backoff = Math.min(8, backoff * 2);
    }

    private void connect() {
        if (stopping || !awake || link != null) return;
        try {
            CursorDevice board = CursorDevice.find(manager);
            if (board == null) {
                requestedDevice = -1;
                retry("等待连接板 2 的 USB 数据线…");
                return;
            }
            if (!manager.hasPermission(board.device())) {
                if (requestedDevice != board.device().getDeviceId()) {
                    requestedDevice = board.device().getDeviceId();
                    board.request(this, GRANT);
                }
                retry("等待 USB 授权。若已拒绝，可在 App 内再次点启动。");
                return;
            }
            requestedDevice = -1;
            status = "正在与板 2 同步…";
            link = new Link(board);
            sendScreen();
            if (link != null) worker.post(link);
        } catch (SecurityException | IllegalStateException | IllegalArgumentException unavailable) {
            disconnect();
            retry("USB 暂不可用，正在重试。请检查连接和 USB 权限。");
        }
    }

    private int rotation() {
        return getSystemService(DisplayManager.class).getDisplay(Display.DEFAULT_DISPLAY).getRotation();
    }

    private void sendScreen() {
        main.removeCallbacks(heartbeat);
        if (link == null) return;
        if (!Settings.canDrawOverlays(this)) {
            finish("悬浮窗权限已关闭，请重新授权。");
            return;
        }
        if (cursorView.wasAttached && !cursorView.isAttachedToWindow() && !addOverlay()) {
            finish("悬浮窗无法显示，请检查权限后重新启动。");
            return;
        }
        var bounds = window.getMaximumWindowMetrics().getBounds();
        int orientation = rotation();
        boolean stale = cursorView.getVisibility() == View.VISIBLE &&
                SystemClock.elapsedRealtime() - lastVisible >= 700;
        if (cursorView.rotation != orientation || stale) {
            cursorView.setVisibility(View.INVISIBLE);
            speed.setDragging(false);
            link.wire.acknowledge(-1);
        }
        int requested = getSharedPreferences(CursorSpeed.PREFS, MODE_PRIVATE)
                .getInt(CursorSpeed.KEY, CursorSpeed.DEFAULT);
        link.outgoing.set(link.wire.screen(speed.screenPacket(bounds.width(), bounds.height(), orientation, requested)));
        main.postDelayed(heartbeat, cursorView.getVisibility() == View.VISIBLE ? 200 : 1000);
    }

    private void display(Link source) {
        CursorWire.Report state = source.latest.getAndSet(null);
        if (link != source || state == null || stopping) return;
        backoff = 1;
        if (state.rotation() != rotation()) {
            sendScreen();
            return;
        }
        cursorView.rotation = state.rotation();
        speed.setDragging(state.down());
        if (state.visible()) {
            lastVisible = SystemClock.elapsedRealtime();
            cursorView.setPosition(state.x() / (float)CursorWire.LIMIT, state.y() / (float)CursorWire.LIMIT);
            cursorView.setVisibility(View.VISIBLE);
            status = "USB 光标已显示。再按启停键恢复普通映射。";
        } else {
            cursorView.setVisibility(View.INVISIBLE);
            status = "USB 已连接。按光标启停键显示光标。";
        }
        // Only acknowledge a new display state. A reply to every hidden
        // heartbeat would make the two endpoints continuously echo each other.
        if (source.wire.acknowledge(state.generation())) sendScreen();
    }

    // One worker owns opening, all bulk transfers and closing. A short read
    // timeout is normal while idle. Only 5s without valid replies is a fault.
    private final class Link implements Runnable {
        final CursorDevice board;
        final CursorWire wire = new CursorWire(ThreadLocalRandom.current().nextInt());
        final AtomicReference<byte[]> outgoing = new AtomicReference<>();
        final AtomicReference<CursorWire.Report> latest = new AtomicReference<>();
        volatile boolean cancelled;
        Link(CursorDevice device) { board = device; }

        @Override public void run() {
            if (cancelled) return;
            UsbDeviceConnection usb = null;
            String failure = "USB 连接已结束。";
            try {
                usb = manager.openDevice(board.device());
                if (usb == null) {
                    failure = "Android 未能打开板 2 的 USB 设备，请重新插拔并允许 USB 访问。";
                    return;
                }
                if (!usb.claimInterface(board.data(), false)) {
                    failure = "无法占用板 2 的 USB 数据接口，请断开其他占用该接口的应用后重试。";
                    return;
                }
                try {
                    failure = exchange(usb);
                } finally {
                    if (cancelled) write(usb, wire.screen(null));
                    usb.releaseInterface(board.data());
                }
            } catch (SecurityException | IllegalStateException | IllegalArgumentException lost) {
                failure = "板 2 USB 通信异常：" + lost.getClass().getSimpleName() + "。请重新插拔后重试。";
            } finally {
                if (usb != null) usb.close();
                final String result = failure;
                main.post(() -> {
                    if (link != this) return;
                    disconnect();
                    retry(result);
                });
            }
        }

        private boolean write(UsbDeviceConnection usb, byte[] packet) {
            return usb.bulkTransfer(board.output(), packet, packet.length, 150) == packet.length;
        }

        private String exchange(UsbDeviceConnection usb) {
            byte[] buffer = new byte[64];
            long lastReply = SystemClock.elapsedRealtime();
            boolean visible = false;
            long receivedBytes = 0;
            int invalidTransfers = 0;
            while (!cancelled && SystemClock.elapsedRealtime() - lastReply < 5000) {
                byte[] screen = outgoing.getAndSet(null);
                if (screen != null && !write(usb, screen))
                    return "USB 已打开，但向板 2 发送数据失败，请检查数据线或 USB 转接头。";
                int count = usb.bulkTransfer(board.input(), buffer, buffer.length, visible ? 50 : 250);
                if (count > 0) receivedBytes += count;
                CursorWire.Report last = null;
                for (int off = 0; off + CursorWire.SIZE <= count; off += CursorWire.SIZE) {
                    var report = wire.parse(buffer, off);
                    if (report != null) last = report;
                    else invalidTransfers++;
                }
                if (last != null) {
                    lastReply = SystemClock.elapsedRealtime();
                    visible = last.visible();
                    if (latest.getAndSet(last) == null) main.post(() -> display(this));
                } else if (count < 0) SystemClock.sleep(5);
            }
            if (cancelled) return "USB 光标服务已断开。";
            if (receivedBytes == 0)
                return "已连接板 2，但 5 秒内没有收到 USB 数据。请确认板 2 固件已更新，并尝试重新插拔。";
            return "收到板 2 USB 数据，但未获得有效响应（累计 " + receivedBytes + " 字节，" +
                    invalidTransfers + " 个无效帧）。请确认固件与 App 版本匹配。";
        }
    }

    private void disconnect() {
        main.removeCallbacks(heartbeat);
        if (link != null) link.cancelled = true;
        link = null;
        speed.setDragging(false);
        if (cursorView != null) cursorView.setVisibility(View.INVISIBLE);
    }

    private void finish(String message) {
        stopping = true;
        status = message;
        getSharedPreferences(CursorSpeed.PREFS, MODE_PRIVATE).edit().putBoolean(ENABLED, false).apply();
        stopSelf();
    }

    @Override public void onDestroy() {
        stopping = true;
        main.removeCallbacksAndMessages(null);
        if (registered) unregisterReceiver(events);
        disconnect();
        if (worker != null) io.quitSafely();
        if (cursorView != null) {
            try { window.removeView(cursorView); } catch (IllegalArgumentException ignored) { }
            cursorView = null;
        }
        super.onDestroy();
    }

    private final class CursorView extends View {
        private final Paint halo = new Paint(Paint.ANTI_ALIAS_FLAG);
        private final Paint pointer = new Paint(Paint.ANTI_ALIAS_FLAG);
        private final Path arrow = new Path();
        private final PointF position = new PointF(.5f, .5f);
        private final float haloRadius;
        private int rotation = -1;
        private boolean wasAttached;

        @Override protected void onAttachedToWindow() {
            super.onAttachedToWindow();
            wasAttached = true;
        }

        CursorView() {
            super(CursorService.this);
            halo.setColor(0x553b82f6);
            halo.setStyle(Paint.Style.FILL);
            pointer.setColor(Color.WHITE);
            pointer.setStyle(Paint.Style.FILL);
            pointer.setShadowLayer(6, 1, 2, 0xaa000000);
            float density = getResources().getDisplayMetrics().density;
            haloRadius = 18 * density;
            float d = 24 * density;
            arrow.moveTo(0, 0);
            arrow.lineTo(0, d);
            arrow.lineTo(d * .35f, d * .65f);
            arrow.lineTo(d * .7f, d * 1.25f);
            arrow.lineTo(d * .95f, d * 1.1f);
            arrow.lineTo(d * .6f, d * .5f);
            arrow.close();
        }

        void setPosition(float x, float y) {
            if (position.equals(x, y)) return;
            position.set(x, y);
            postInvalidateOnAnimation();
        }

        @Override protected void onDraw(Canvas canvas) {
            float x = position.x * (getWidth() - 1);
            float y = position.y * (getHeight() - 1);
            canvas.save();
            canvas.translate(x, y);
            canvas.drawCircle(0, 0, haloRadius, halo);
            canvas.drawPath(arrow, pointer);
            canvas.restore();
        }
    }
}
