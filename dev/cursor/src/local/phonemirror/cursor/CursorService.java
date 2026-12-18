package local.phonemirror.cursor;

import android.annotation.SuppressLint;
import android.app.Notification;
import android.app.NotificationChannel;
import android.app.NotificationManager;
import android.app.PendingIntent;
import android.app.Service;
import android.bluetooth.BluetoothAdapter;
import android.bluetooth.BluetoothDevice;
import android.bluetooth.BluetoothGatt;
import android.bluetooth.BluetoothGattCallback;
import android.bluetooth.BluetoothGattCharacteristic;
import android.bluetooth.BluetoothGattDescriptor;
import android.bluetooth.BluetoothGattService;
import android.bluetooth.BluetoothManager;
import android.bluetooth.BluetoothProfile;
import android.bluetooth.BluetoothStatusCodes;
import android.bluetooth.le.BluetoothLeScanner;
import android.bluetooth.le.ScanCallback;
import android.bluetooth.le.ScanFilter;
import android.bluetooth.le.ScanResult;
import android.bluetooth.le.ScanSettings;
import android.content.Intent;
import android.graphics.Canvas;
import android.graphics.Color;
import android.graphics.Paint;
import android.graphics.Path;
import android.graphics.PointF;
import android.graphics.PixelFormat;
import android.hardware.display.DisplayManager;
import android.os.Handler;
import android.os.IBinder;
import android.os.Looper;
import android.os.ParcelUuid;
import android.os.SystemClock;
import android.provider.Settings;
import android.view.Gravity;
import android.view.View;
import android.view.WindowManager;

import java.util.List;
import java.util.UUID;

@SuppressLint("MissingPermission")
public final class CursorService extends Service {
    static volatile String status = "等待启动";
    private static final UUID CURSOR_SERVICE = UUID.fromString("3a1d0090-a002-4e58-b127-41811ba67308");
    private static final UUID CURSOR_DATA = UUID.fromString("3a1d0091-a002-4e58-b127-41811ba67308");
    private static final UUID CURSOR_SCREEN = UUID.fromString("3a1d0092-a002-4e58-b127-41811ba67308");
    private static final UUID CLIENT_CONFIG = UUID.fromString("00002902-0000-1000-8000-00805f9b34fb");
    private static final int LIMIT = 32767;
    private final CursorSpeed speed = new CursorSpeed();
    private final Handler main = new Handler(Looper.getMainLooper());
    private BluetoothLeScanner scanner;
    private volatile BluetoothGatt gatt;
    private BluetoothGattCharacteristic cursorScreen;
    private WindowManager window;
    private CursorView cursorView;
    private boolean subscribed, receivedCursor, stopping;
    private long lastCursor;
    private final Runnable timeout = this::awaitNextCursor;
    private final Runnable retryScan = this::startScan;
    private final Object cursorPacketLock = new Object();
    private byte[] latestCursorPacket;
    private final Runnable deliverCursor = () -> {
        byte[] packet;
        synchronized (cursorPacketLock) {
            packet = latestCursorPacket;
            latestCursorPacket = null;
        }
        if (packet != null && subscribed) consume(packet);
    };
    private final Runnable heartbeat = new Runnable() {
        @Override public void run() {
            if (!subscribed || gatt == null) return;
            if (!Settings.canDrawOverlays(CursorService.this)) {
                finish("悬浮窗权限已关闭，请重新授权。");
                return;
            }
            if (receivedCursor && SystemClock.elapsedRealtime() - lastCursor >= 600) {
                awaitNextCursor();
                return;
            }
            var bounds = window.getMaximumWindowMetrics().getBounds();
            int w = bounds.width(), h = bounds.height();
            int rotation = rotation();
            int requested = getSharedPreferences(CursorSpeed.PREFS, MODE_PRIVATE)
                    .getInt(CursorSpeed.KEY, CursorSpeed.DEFAULT);
            byte[] packet = speed.screenPacket(w, h, rotation, requested);
            if (cursorView != null && cursorView.rotation != rotation) cursorView.setVisibility(View.INVISIBLE);
            try {
                gatt.writeCharacteristic(cursorScreen, packet, BluetoothGattCharacteristic.WRITE_TYPE_NO_RESPONSE);
            } catch (IllegalStateException | SecurityException error) {
                finish("无法向板 2 发送屏幕信息。请检查蓝牙权限后重试。");
                return;
            }
            main.postDelayed(this, 150);
        }
    };

    @Override public IBinder onBind(Intent intent) { return null; }

    @Override public int onStartCommand(Intent intent, int flags, int id) {
        if (intent != null && "stop".equals(intent.getAction())) {
            stopSelf();
            return START_NOT_STICKY;
        }
        if (gatt != null || scanner != null || cursorView != null) return START_NOT_STICKY;
        createNotification();
        if (!Settings.canDrawOverlays(this)) {
            finish("请先允许悬浮窗权限。");
            return START_NOT_STICKY;
        }
        stopping = false;
        if (!addOverlay()) return START_NOT_STICKY;
        startScan();
        return START_NOT_STICKY;
    }

    private void createNotification() {
        NotificationManager manager = getSystemService(NotificationManager.class);
        CharSequence appName = getApplicationInfo().loadLabel(getPackageManager());
        manager.createNotificationChannel(new NotificationChannel("cursor", appName, NotificationManager.IMPORTANCE_LOW));
        PendingIntent stop = PendingIntent.getService(this, 7,
                new Intent(this, CursorService.class).setAction("stop"), PendingIntent.FLAG_IMMUTABLE);
        Notification notification = new Notification.Builder(this, "cursor")
                .setSmallIcon(android.R.drawable.ic_menu_compass)
                .setContentTitle(appName)
                .setContentText("按光标启停键显示光标（默认 End）")
                .setOngoing(true)
                .addAction(new Notification.Action.Builder(null, "停止", stop).build())
                .build();
        startForeground(7, notification,
                android.content.pm.ServiceInfo.FOREGROUND_SERVICE_TYPE_CONNECTED_DEVICE);
    }

    private boolean addOverlay() {
        window = getSystemService(WindowManager.class);
        cursorView = new CursorView();
        WindowManager.LayoutParams params = new WindowManager.LayoutParams(
                WindowManager.LayoutParams.MATCH_PARENT, WindowManager.LayoutParams.MATCH_PARENT,
                WindowManager.LayoutParams.TYPE_APPLICATION_OVERLAY,
                WindowManager.LayoutParams.FLAG_NOT_FOCUSABLE |
                        WindowManager.LayoutParams.FLAG_NOT_TOUCHABLE |
                        WindowManager.LayoutParams.FLAG_LAYOUT_IN_SCREEN |
                        WindowManager.LayoutParams.FLAG_HARDWARE_ACCELERATED,
                PixelFormat.TRANSLUCENT);
        params.gravity = Gravity.TOP | Gravity.LEFT;
        params.setFitInsetsTypes(0);
        params.layoutInDisplayCutoutMode = WindowManager.LayoutParams.LAYOUT_IN_DISPLAY_CUTOUT_MODE_ALWAYS;
        // Android uses the window alpha to decide whether touches can pass through it.
        params.alpha = .78f;
        cursorView.setVisibility(View.INVISIBLE);
        try {
            window.addView(cursorView, params);
            return true;
        } catch (WindowManager.BadTokenException | SecurityException error) {
            finish("悬浮窗权限未生效，请重新开启后重试。");
            return false;
        }
    }

    private void startScan() {
        BluetoothManager manager = getSystemService(BluetoothManager.class);
        BluetoothAdapter adapter = manager == null ? null : manager.getAdapter();
        scanner = adapter == null || !adapter.isEnabled() ? null : adapter.getBluetoothLeScanner();
        if (scanner == null) {
            finish("请先打开蓝牙。");
            return;
        }
        status = "等待开启板 2 的光标模式（默认 End）…";
        try {
            scanner.startScan(List.of(new ScanFilter.Builder().setServiceUuid(new ParcelUuid(CURSOR_SERVICE)).build()),
                    new ScanSettings.Builder().setScanMode(ScanSettings.SCAN_MODE_LOW_LATENCY).build(), scan);
        } catch (IllegalStateException | SecurityException error) {
            finish("无法启动蓝牙扫描，请重试。");
        }
    }

    private final ScanCallback scan = new ScanCallback() {
        @Override public void onScanResult(int type, ScanResult result) {
            main.post(() -> {
                if (scanner == null || stopping) return;
                stopScan();
                main.removeCallbacks(timeout);
                status = "已找到第 2 块板，正在连接…";
                main.postDelayed(timeout, 12000);
                try {
                    gatt = result.getDevice().connectGatt(CursorService.this, false, callback,
                            BluetoothDevice.TRANSPORT_LE);
                } catch (SecurityException error) {
                    finish("请允许附近设备权限后重试。");
                    return;
                }
                if (gatt == null) finish("无法连接第 2 块板。");
            });
        }
        @Override public void onScanFailed(int error) { main.post(() -> {
            if (scanner != null && !stopping) finish("蓝牙扫描失败，请重试。");
        }); }
    };

    private int rotation() {
        return getSystemService(DisplayManager.class).getDisplay(android.view.Display.DEFAULT_DISPLAY).getRotation();
    }

    private final BluetoothGattCallback callback = new BluetoothGattCallback() {
        @Override public void onConnectionStateChange(BluetoothGatt link, int result, int state) {
            main.post(() -> {
                if (link != gatt) return;
                if (result != BluetoothGatt.GATT_SUCCESS || state == BluetoothProfile.STATE_DISCONNECTED) {
                    awaitNextCursor();
                } else if (state == BluetoothProfile.STATE_CONNECTED && !link.discoverServices()) {
                    finish("无法读取第 2 块板的光标服务。");
                }
            });
        }

        @Override public void onServicesDiscovered(BluetoothGatt link, int result) {
            main.post(() -> {
                if (link != gatt) return;
                if (result != BluetoothGatt.GATT_SUCCESS) {
                    finish("无法读取第 2 块板的光标服务。"); return;
                }
                BluetoothGattService service = link.getService(CURSOR_SERVICE);
                var data = service == null ? null : service.getCharacteristic(CURSOR_DATA);
                cursorScreen = service == null ? null : service.getCharacteristic(CURSOR_SCREEN);
                if (data == null || cursorScreen == null) {
                    finish("没有找到完整的光标服务，请确认板 2 已更新。"); return;
                }
                if (!link.setCharacteristicNotification(data, true)) {
                    finish("无法启用光标通知。"); return;
                }
                BluetoothGattDescriptor descriptor = data.getDescriptor(CLIENT_CONFIG);
                if (descriptor == null) {
                    finish("光标服务缺少通知描述符。"); return;
                }
                if (link.writeDescriptor(descriptor, BluetoothGattDescriptor.ENABLE_NOTIFICATION_VALUE)
                        != BluetoothStatusCodes.SUCCESS) finish("无法启用光标通知。");
            });
        }

        @Override public void onDescriptorWrite(BluetoothGatt link, BluetoothGattDescriptor descriptor, int result) {
            main.post(() -> {
                if (link != gatt || !CLIENT_CONFIG.equals(descriptor.getUuid())) return;
                if (result != BluetoothGatt.GATT_SUCCESS) finish("光标通知启用失败。");
                else {
                    subscribed = true;
                    status = "已连接板 2，正在等待光标数据…";
                    link.requestConnectionPriority(BluetoothGatt.CONNECTION_PRIORITY_HIGH);
                    main.post(heartbeat);
                }
            });
        }

        @Override public void onCharacteristicChanged(BluetoothGatt link, BluetoothGattCharacteristic item, byte[] value) {
            if (!CURSOR_DATA.equals(item.getUuid()) || value.length < 9 || value[0] != 1) return;
            synchronized (cursorPacketLock) {
                if (link != gatt) return;
                if (latestCursorPacket == null) main.post(deliverCursor);
                // The board sends absolute coordinates, so superseded samples can be dropped.
                latestCursorPacket = value;
            }
        }
    };

    private void consume(byte[] packet) {
        if (cursorView == null) return;
        int x = (packet[2] & 255) | ((packet[3] & 255) << 8);
        int y = (packet[4] & 255) | ((packet[5] & 255) << 8);
        if (x > LIMIT || y > LIMIT || (packet[7] != 0 && packet[7] != 1)) return;
        lastCursor = SystemClock.elapsedRealtime();
        receivedCursor = true;
        speed.setDragging(packet[7] == 1 && packet[6] == 1);
        main.removeCallbacks(timeout);
        if (packet[7] == 0) {
            cursorView.setVisibility(View.INVISIBLE);
            status = "普通映射已启用。按光标启停键显示光标。";
            return;
        }
        if (packet[8] != rotation()) return;
        cursorView.rotation = packet[8];
        cursorView.setPosition(x / (float) LIMIT, y / (float) LIMIT);
        cursorView.setVisibility(View.VISIBLE);
        status = "光标模式已启用。再按光标启停键恢复映射。";
    }

    private void stopScan() {
        if (scanner != null) {
            try { scanner.stopScan(scan); } catch (IllegalStateException | SecurityException ignored) { }
            scanner = null;
        }
    }

    private void closeLink() {
        main.removeCallbacks(timeout);
        main.removeCallbacks(heartbeat);
        subscribed = receivedCursor = false;
        speed.setDragging(false);
        cursorScreen = null;
        if (cursorView != null) cursorView.setVisibility(View.INVISIBLE);
        BluetoothGatt link;
        synchronized (cursorPacketLock) {
            link = gatt;
            gatt = null;
            latestCursorPacket = null;
            main.removeCallbacks(deliverCursor);
        }
        if (link != null) {
            try { link.disconnect(); } catch (Exception ignored) { }
            try { link.close(); } catch (Exception ignored) { }
        }
    }

    private void awaitNextCursor() {
        closeLink();
        if (stopping) return;
        status = "蓝牙已断开，正在准备重新寻找板 2…";
        main.removeCallbacks(retryScan);
        main.postDelayed(retryScan, 1500);
    }

    private void finish(String message) {
        stopping = true;
        status = message;
        stopSelf();
    }

    @Override public void onDestroy() {
        main.removeCallbacksAndMessages(null);
        stopScan();
        closeLink();
        if (cursorView != null && window != null) {
            try { window.removeView(cursorView); } catch (IllegalArgumentException ignored) { }
            cursorView = null;
        }
        if (!stopping) status = "光标服务已停止。";
        stopping = true;
        super.onDestroy();
    }

    private final class CursorView extends View {
        private final Paint halo = new Paint(Paint.ANTI_ALIAS_FLAG);
        private final Paint pointer = new Paint(Paint.ANTI_ALIAS_FLAG);
        private final Path arrow = new Path();
        private final PointF position = new PointF(.5f, .5f);
        private final float haloRadius;
        private int rotation = -1;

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
