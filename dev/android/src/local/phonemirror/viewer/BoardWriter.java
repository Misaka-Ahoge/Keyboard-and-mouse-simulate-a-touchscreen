package local.phonemirror.viewer;

import android.annotation.SuppressLint;
import android.bluetooth.*;
import android.bluetooth.le.*;
import android.content.Context;
import android.os.Handler;
import android.os.Looper;
import android.os.ParcelUuid;
import java.util.List;
import java.util.UUID;
import java.util.function.BiConsumer;
import local.phonemirror.shared.UsbPreset;

@SuppressLint("MissingPermission") // The activity requests scan/connect before starting the writer.
final class BoardWriter implements AutoCloseable {
    private static final UUID SERVICE = uuid(0), DATA = uuid(1), STATUS = uuid(2);
    private static UUID uuid(int n) { return UUID.fromString("3a1d008" + n + "-a002-4e58-b127-41811ba67308"); }
    private final Context context;
    private final BiConsumer<String, Boolean> feedback;
    private final Handler main = new Handler(Looper.getMainLooper());
    private BluetoothLeScanner scanner;
    private BluetoothGatt gatt;
    private BluetoothGattCharacteristic data, status;
    private byte[] bytes;
    private UsbPreset preset;
    private int offset;
    private boolean sent, active;
    private final Runnable timeout = () -> finish("写入未完成。请重新长按第 2 块板的 BOOT 后再试。");

    BoardWriter(Context context, BiConsumer<String, Boolean> feedback) {
        this.context = context; this.feedback = feedback;
    }
    void start(byte[] payload) {
        close();
        BluetoothManager manager = context.getSystemService(BluetoothManager.class);
        BluetoothAdapter adapter = manager == null ? null : manager.getAdapter();
        if (adapter == null || !adapter.isEnabled()) { finish("请先开启蓝牙，再重试。"); return; }
        scanner = adapter.getBluetoothLeScanner();
        if (scanner == null) { finish("无法启动蓝牙扫描，请检查蓝牙设置。"); return; }
        bytes = payload; preset = UsbPreset.fromCommand(payload);
        offset = 0; sent = false; active = true;
        try {
            scanner.startScan(List.of(new ScanFilter.Builder().setServiceUuid(new ParcelUuid(SERVICE)).build()),
                    new ScanSettings.Builder().setScanMode(ScanSettings.SCAN_MODE_LOW_LATENCY).build(), scan);
            feedback.accept("正在寻找第 2 块板…若尚未开启，请长按板上的 BOOT 两秒。", true);
            main.postDelayed(timeout, 20000);
        } catch (IllegalStateException | SecurityException e) { finish("无法扫描，请检查蓝牙及附近设备权限。"); }
    }
    private final ScanCallback scan = new ScanCallback() {
        @Override public void onScanResult(int type, ScanResult result) {
            main.post(() -> {
                if (!active || scanner == null) return;
                stopScan();
                main.removeCallbacks(timeout);
                main.postDelayed(timeout, 65000);
                feedback.accept("已找到第 2 块板，正在连接…", true);
                try {
                    gatt = result.getDevice().connectGatt(context, false, callback, BluetoothDevice.TRANSPORT_LE);
                } catch (SecurityException e) { finish("无法连接，请允许附近设备权限。"); }
                if (gatt == null && active) finish("无法连接第 2 块板，请重试。");
            });
        }
        @Override public void onScanFailed(int error) { main.post(() -> {
            if (active && scanner != null) finish("蓝牙扫描失败，请重新打开蓝牙后再试。");
        }); }
    };
    private final BluetoothGattCallback callback = new BluetoothGattCallback() {
        @Override public void onConnectionStateChange(BluetoothGatt link, int result, int state) {
            main.post(() -> {
                if (link != gatt) return;
                if (result != BluetoothGatt.GATT_SUCCESS || state == BluetoothProfile.STATE_DISCONNECTED) {
                    finish("蓝牙连接已断开。若未收到保存确认，请重新写入。");
                } else if (state == BluetoothProfile.STATE_CONNECTED && !link.discoverServices()) {
                    finish("无法读取板子的写入服务，请重试。");
                }
            });
        }
        @Override public void onServicesDiscovered(BluetoothGatt link, int result) {
            main.post(() -> {
                if (link != gatt) return;
                BluetoothGattService service = link.getService(SERVICE);
                if (result != BluetoothGatt.GATT_SUCCESS || service == null ||
                        (data = service.getCharacteristic(DATA)) == null || (status = service.getCharacteristic(STATUS)) == null) {
                    finish("找不到写入服务，请确认第 2 块板已更新固件。"); return;
                }
                write(new byte[]{1, (byte) bytes.length, (byte) (bytes.length >> 8), crc(bytes)});
            });
        }
        @Override public void onCharacteristicWrite(BluetoothGatt link, BluetoothGattCharacteristic item, int result) {
            main.post(() -> {
                if (link != gatt || item != data) return;
                if (result != BluetoothGatt.GATT_SUCCESS) { finish("发送配置失败，请重试。"); return; }
                if (offset == bytes.length) { read(); return; }
                int n = Math.min(17, bytes.length - offset);
                byte[] chunk = new byte[n + 3];
                chunk[0] = 2; chunk[1] = (byte) offset; chunk[2] = (byte) (offset >> 8);
                System.arraycopy(bytes, offset, chunk, 3, n);
                offset += n;
                write(chunk);
            });
        }
        @Override public void onCharacteristicRead(BluetoothGatt link, BluetoothGattCharacteristic item, byte[] value, int result) {
            main.post(() -> {
                if (link != gatt || item != status) return;
                if (result != BluetoothGatt.GATT_SUCCESS || value.length != 1) { finish("无法读取保存结果，请重试。"); return; }
                switch (value[0]) {
                    case 2 -> {
                        if (!sent) {
                            sent = true;
                            feedback.accept(preset == null ? "配置已传到板子。请短按一下第 2 块板的 BOOT 确认保存。"
                                    : "请短按板 2 的 BOOT 确认保存 USB 编号 " + preset.ids + "。", true);
                        }
                        main.postDelayed(BoardWriter.this::read, 450);
                    }
                    case 6 -> main.postDelayed(BoardWriter.this::read, 450);
                    case 3 -> finish(preset == null ? "第 2 块板已确认保存，单机配置已生效。"
                            : "已保存 " + preset.ids + "。请按板 2 的 EN / RESET 重启生效，再允许 USB 访问。");
                    case 4 -> finish(preset == null ? "板子没有保存配置。请检查固件和闪存，再重试。"
                            : "USB 编号未保存。请确认板 2 固件已升级到 1.5.0 或更高版本。");
                    default -> finish("板子没有接收完整配置，请重新长按 BOOT 后再试。");
                }
            });
        }
    };
    private void write(byte[] value) {
        if (gatt.writeCharacteristic(data, value, BluetoothGattCharacteristic.WRITE_TYPE_DEFAULT) != BluetoothStatusCodes.SUCCESS)
            finish("手机无法发送蓝牙数据，请重试。");
    }
    private void read() {
        if (gatt != null && !gatt.readCharacteristic(status)) finish("无法读取板子的保存结果，请重试。");
    }
    private static byte crc(byte[] data) {
        int crc = 0;
        for (byte value : data) {
            crc ^= value & 255;
            for (int i = 0; i < 8; ++i) crc = ((crc << 1) ^ ((crc & 128) == 0 ? 0 : 7)) & 255;
        }
        return (byte) crc;
    }
    private void stopScan() {
        if (scanner != null) {
            try { scanner.stopScan(scan); } catch (SecurityException | IllegalStateException ignored) { }
            scanner = null;
        }
    }
    private void finish(String result) { close(); feedback.accept(result, false); }
    @Override public void close() {
        active = false;
        main.removeCallbacksAndMessages(null);
        stopScan();
        if (gatt != null) {
            BluetoothGatt link = gatt; gatt = null;
            try { link.disconnect(); } catch (SecurityException ignored) { }
            try { link.close(); } catch (SecurityException ignored) { }
        }
    }
}
