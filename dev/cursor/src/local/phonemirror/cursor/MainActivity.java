package local.phonemirror.cursor;

import android.Manifest;
import android.app.Activity;
import android.app.AlertDialog;
import android.app.NotificationManager;
import android.content.ActivityNotFoundException;
import android.content.Intent;
import android.content.pm.PackageManager;
import android.net.Uri;
import android.os.Build;
import android.os.Bundle;
import android.os.Handler;
import android.os.Looper;
import android.provider.Settings;
import android.view.Gravity;
import android.widget.Button;
import android.widget.LinearLayout;
import android.widget.ScrollView;
import android.widget.SeekBar;
import android.widget.TextView;
import android.widget.Toast;

public final class MainActivity extends Activity {
    private static final String PROJECT_URL = "https://github.com/Misaka-Ahoge/Keyboard-and-mouse-simulate-a-touchscreen";
    private static final String QQ_GROUP = "1135794721";
    private static final int PERMISSIONS = 20, NOTIFICATIONS = 21;
    private static final String ASKED = "askedNotifications";
    private Button notificationSettings;
    private TextView status;
    private final Handler main = new Handler(Looper.getMainLooper());
    private final Runnable refresh = new Runnable() {
        @Override public void run() {
            updateStatus();
            main.postDelayed(this, 250);
        }
    };

    @Override public void onCreate(Bundle state) {
        super.onCreate(state);
        LinearLayout page = new LinearLayout(this);
        page.setOrientation(LinearLayout.VERTICAL);
        int pad = Math.round(24 * getResources().getDisplayMetrics().density);
        page.setPadding(pad, pad * 2, pad, pad);
        ScrollView scroll = new ScrollView(this);
        scroll.addView(page);
        setContentView(scroll);

        TextView title = new TextView(this);
        title.setText(getApplicationInfo().loadLabel(getPackageManager()));
        title.setTextSize(28);
        page.addView(title);
        TextView help = new TextView(this);
        help.setText("启动服务后按 End 显示光标，再按一次恢复普通映射。启停键可在映射编辑器中修改。鼠标左键可点击和拖动。\n\n请允许悬浮窗和附近设备权限。允许通知后，还能从通知栏停止服务。");
        help.setPadding(0, pad / 2, 0, pad);
        page.addView(help);
        addSpeedControl(page, pad);

        Button overlay = new Button(this);
        overlay.setText("设置悬浮窗权限");
        overlay.setAllCaps(false);
        overlay.setOnClickListener(v -> openOverlaySettings());
        page.addView(overlay);

        Button start = new Button(this);
        start.setText("启动光标服务");
        start.setAllCaps(false);
        start.setOnClickListener(v -> startCursor());
        page.addView(start);

        Button stop = new Button(this);
        stop.setText("停止光标服务");
        stop.setAllCaps(false);
        stop.setOnClickListener(v -> stopService(new Intent(this, CursorService.class)));
        page.addView(stop);

        notificationSettings = new Button(this);
        notificationSettings.setText("开启通知栏停止按钮");
        notificationSettings.setOnClickListener(v -> startActivity(
                new Intent(Settings.ACTION_APP_NOTIFICATION_SETTINGS)
                        .putExtra(Settings.EXTRA_APP_PACKAGE, getPackageName())));
        page.addView(notificationSettings);

        status = new TextView(this);
        status.setGravity(Gravity.START);
        status.setPadding(0, pad / 2, 0, 0);
        page.addView(status);
        Button about = new Button(this);
        about.setText("项目来源");
        about.setAllCaps(false);
        about.setOnClickListener(view -> showProjectInfo());
        page.addView(about);
        updateStatus();
    }

    private void addSpeedControl(LinearLayout page, int pad) {
        var prefs = getSharedPreferences(CursorSpeed.PREFS, MODE_PRIVATE);
        TextView label = new TextView(this);
        label.setTextSize(18);
        page.addView(label);
        SeekBar slider = new SeekBar(this);
        slider.setMin(CursorSpeed.MIN);
        slider.setMax(CursorSpeed.MAX);
        slider.setContentDescription("光标速度");
        slider.setKeyProgressIncrement(1);
        var listener = new SeekBar.OnSeekBarChangeListener() {
            @Override public void onProgressChanged(SeekBar bar, int value, boolean user) {
                String scale = (value / 10) + "." + (value % 10) + " 倍";
                label.setText("光标速度  " + scale);
                bar.setStateDescription(scale);
                if (user) prefs.edit().putInt(CursorSpeed.KEY, value).apply();
            }
            @Override public void onStartTrackingTouch(SeekBar bar) {}
            @Override public void onStopTrackingTouch(SeekBar bar) {}
        };
        slider.setProgress(CursorSpeed.clamp(prefs.getInt(CursorSpeed.KEY, CursorSpeed.DEFAULT)));
        slider.setOnSeekBarChangeListener(listener);
        listener.onProgressChanged(slider, slider.getProgress(), false);
        page.addView(slider);
        LinearLayout presets = new LinearLayout(this);
        for (int value : new int[]{10, CursorSpeed.DEFAULT, 40}) {
            Button button = new Button(this);
            button.setText(value == 10 ? "原速 1×" : value == CursorSpeed.DEFAULT ? "默认 2×" : "快速 4×");
            button.setOnClickListener(v -> {
                slider.setProgress(value);
                prefs.edit().putInt(CursorSpeed.KEY, value).apply();
            });
            presets.addView(button, new LinearLayout.LayoutParams(0, LinearLayout.LayoutParams.WRAP_CONTENT, 1));
        }
        page.addView(presets);
        TextView hint = new TextView(this);
        hint.setText("0.5–6.0 倍，自动保存。拖动时调速会在松开鼠标后生效。");
        hint.setPadding(0, 0, 0, pad / 2);
        page.addView(hint);
    }

    private void showProjectInfo() {
        new AlertDialog.Builder(this)
                .setTitle("项目来源")
                .setMessage("键鼠模拟触摸屏\n原作者：Misaka-Ahoge\nQQ 群：" + QQ_GROUP
                        + "\n\nGitHub 仓库：\n" + PROJECT_URL)
                .setNeutralButton("复制群号", (dialog, which) -> {
                    android.content.ClipboardManager clipboard = getSystemService(android.content.ClipboardManager.class);
                    clipboard.setPrimaryClip(android.content.ClipData.newPlainText("QQ 群号", QQ_GROUP));
                })
                .setNegativeButton("关闭", null)
                .setPositiveButton("打开仓库", (dialog, which) -> {
                    try {
                        startActivity(new Intent(Intent.ACTION_VIEW, Uri.parse(PROJECT_URL)));
                    } catch (ActivityNotFoundException unavailable) {
                        Toast.makeText(this, "未找到可打开仓库链接的浏览器", Toast.LENGTH_SHORT).show();
                    }
                })
                .show();
    }

    private void openOverlaySettings() {
        startActivity(new Intent(Settings.ACTION_MANAGE_OVERLAY_PERMISSION,
                Uri.parse("package:" + getPackageName())));
    }

    private void startCursor() {
        if (!Settings.canDrawOverlays(this)) {
            status.setText("请先允许悬浮窗权限。");
            openOverlaySettings();
            return;
        }
        if (Build.VERSION.SDK_INT >= 31 &&
                (checkSelfPermission(Manifest.permission.BLUETOOTH_SCAN) != PackageManager.PERMISSION_GRANTED ||
                 checkSelfPermission(Manifest.permission.BLUETOOTH_CONNECT) != PackageManager.PERMISSION_GRANTED)) {
            requestPermissions(new String[]{Manifest.permission.BLUETOOTH_SCAN, Manifest.permission.BLUETOOTH_CONNECT}, PERMISSIONS);
            return;
        }
        var prefs = getSharedPreferences(CursorSpeed.PREFS, MODE_PRIVATE);
        if (Build.VERSION.SDK_INT >= 33 &&
                checkSelfPermission(Manifest.permission.POST_NOTIFICATIONS) != PackageManager.PERMISSION_GRANTED &&
                !prefs.getBoolean(ASKED, false)) {
            prefs.edit().putBoolean(ASKED, true).apply();
            requestPermissions(new String[]{Manifest.permission.POST_NOTIFICATIONS}, NOTIFICATIONS);
            return;
        }
        Intent service = new Intent(this, CursorService.class);
        if (Build.VERSION.SDK_INT >= 26) startForegroundService(service); else startService(service);
    }

    private void updateStatus() {
        if (status != null) status.setText(CursorService.status);
    }

    private void updateNotificationSettings() {
        NotificationManager manager = getSystemService(NotificationManager.class);
        var channel = manager.getNotificationChannel("cursor");
        boolean visible = manager.areNotificationsEnabled() &&
                (channel == null || channel.getImportance() != NotificationManager.IMPORTANCE_NONE);
        notificationSettings.setVisibility(visible ? android.view.View.GONE : android.view.View.VISIBLE);
    }

    @Override protected void onResume() {
        super.onResume();
        updateNotificationSettings();
        main.post(refresh);
    }

    @Override protected void onPause() {
        main.removeCallbacks(refresh);
        super.onPause();
    }

    @Override public void onRequestPermissionsResult(int request, String[] permissions, int[] results) {
        super.onRequestPermissionsResult(request, permissions, results);
        if (request == NOTIFICATIONS) {
            updateNotificationSettings();
            if (results.length > 0 && results[0] != PackageManager.PERMISSION_GRANTED)
                Toast.makeText(this, "未开启通知，仍可在本页停止光标服务。", Toast.LENGTH_LONG).show();
            startCursor();
            return;
        }
        if (request != PERMISSIONS) return;
        if (checkSelfPermission(Manifest.permission.BLUETOOTH_SCAN) == PackageManager.PERMISSION_GRANTED &&
                checkSelfPermission(Manifest.permission.BLUETOOTH_CONNECT) == PackageManager.PERMISSION_GRANTED)
            startCursor();
        else CursorService.status = "请允许附近设备权限，再启动光标服务。";
    }
}
