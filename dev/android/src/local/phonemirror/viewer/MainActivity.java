package local.phonemirror.viewer;

import android.app.Activity;
import android.app.AlertDialog;
import android.content.ActivityNotFoundException;
import android.content.Intent;
import android.media.projection.MediaProjectionManager;
import android.net.Uri;
import android.os.Bundle;
import android.os.Handler;
import android.os.Looper;
import android.text.InputFilter;
import android.text.InputType;
import android.view.View;
import android.widget.Button;
import android.widget.EditText;
import android.widget.LinearLayout;
import android.widget.ScrollView;
import android.widget.TextView;
import android.widget.Toast;


public final class MainActivity extends Activity {
    private static final String PROJECT_URL = "https://github.com/Misaka-Ahoge/Keyboard-and-mouse-simulate-a-touchscreen";
    private static final String QQ_GROUP = "1135794721";
    private static final int CAPTURE = 1;
    private final Handler main = new Handler(Looper.getMainLooper());
    private EditText address;
    private EditText code;
    private TextView message;
    private Button start;
    private Button stop;
    private String target;
    private String pairing;
    private String lastStatus;
    private boolean authorizing;

    private final Runnable refresh = new Runnable() {
        @Override public void run() {
            if (!CastService.status.equals(lastStatus)) {
                lastStatus = CastService.status;
                message.setText(lastStatus);
            }
            start.setEnabled(!CastService.active && !authorizing);
            stop.setEnabled(CastService.active);
            main.postDelayed(this, 250);
        }
    };

    @Override public void onCreate(Bundle saved) {
        super.onCreate(saved);
        ScrollView scroll = new ScrollView(this);
        LinearLayout panel = new LinearLayout(this);
        panel.setOrientation(LinearLayout.VERTICAL);
        int pad = Math.round(24 * getResources().getDisplayMetrics().density);
        panel.setPadding(pad, pad * 2, pad, pad);
        scroll.addView(panel);
        setContentView(scroll);

        TextView title = new TextView(this);
        title.setText("手机投屏");
        title.setTextSize(28);
        title.setAccessibilityHeading(true);
        panel.addView(title);
        TextView help = new TextView(this);
        help.setText("电脑只接收画面；键鼠仍由两块 ESP32 直接控制手机。");
        help.setPadding(0, pad / 2, 0, pad);
        panel.addView(help);
        address = field(panel, "电脑地址（IP:端口）", 101);
        address.setText(getPreferences(0).getString("address", ""));
        code = field(panel, "配对码（6 位数字）", 102);
        code.setInputType(InputType.TYPE_CLASS_NUMBER);
        code.setFilters(new InputFilter[] {new InputFilter.LengthFilter(6)});
        if (saved != null) {
            target = saved.getString("target");
            pairing = saved.getString("pairing");
            authorizing = saved.getBoolean("authorizing");
        }

        start = new Button(this);
        start.setText("授权并开始投屏");
        start.setOnClickListener(view -> requestCapture());
        panel.addView(start);
        stop = new Button(this);
        stop.setText("停止投屏");
        stop.setOnClickListener(view -> stopService(new Intent(this, CastService.class)));
        panel.addView(stop);
        message = new TextView(this);
        message.setAccessibilityLiveRegion(View.ACCESSIBILITY_LIVE_REGION_POLITE);
        message.setPadding(0, pad / 2, 0, 0);
        panel.addView(message);
        Button offline = new Button(this);
        offline.setText("单机映射 · 编辑和写入");
        offline.setOnClickListener(view -> startActivity(new Intent(this, LayoutActivity.class)));
        panel.addView(offline);
        Button about = new Button(this);
        about.setText("项目来源");
        about.setAllCaps(false);
        about.setOnClickListener(view -> showProjectInfo());
        panel.addView(about);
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

    private EditText field(LinearLayout panel, String label, int id) {
        TextView title = new TextView(this);
        title.setText(label);
        title.setLabelFor(id);
        panel.addView(title);
        EditText field = new EditText(this);
        field.setId(id);
        field.setSingleLine();
        field.setInputType(InputType.TYPE_CLASS_TEXT | InputType.TYPE_TEXT_FLAG_NO_SUGGESTIONS);
        panel.addView(field);
        return field;
    }

    private void requestCapture() {
        target = address.getText().toString().trim();
        pairing = code.getText().toString().trim();
        if (!target.matches("(?:[0-9]{1,3}\\.){3}[0-9]{1,3}:[0-9]{1,5}")) {
            address.setError("请输入接收端显示的 IPv4 地址和端口。");
            return;
        }
        if (!pairing.matches("[0-9]{6}")) {
            code.setError("请输入接收端显示的 6 位数字。");
            return;
        }
        getPreferences(0).edit().putString("address", target).apply();
        authorizing = true;
        start.setEnabled(false);
        MediaProjectionManager manager = getSystemService(MediaProjectionManager.class);
        startActivityForResult(manager.createScreenCaptureIntent(), CAPTURE);
    }

    @Override protected void onActivityResult(int request, int result, Intent data) {
        super.onActivityResult(request, result, data);
        if (request != CAPTURE) return;
        authorizing = false;
        if (result != RESULT_OK || data == null) {
            message.setText("已取消录屏授权。需要投屏时可以重新开始。");
            return;
        }
        startForegroundService(new Intent(this, CastService.class)
                .putExtra("target", target).putExtra("pairing", pairing).putExtra("consent", data));
    }

    @Override protected void onSaveInstanceState(Bundle state) {
        super.onSaveInstanceState(state);
        state.putString("target", target);
        state.putString("pairing", pairing);
        state.putBoolean("authorizing", authorizing);
    }

    @Override protected void onStart() {
        super.onStart();
        main.post(refresh);
    }

    @Override protected void onStop() {
        main.removeCallbacks(refresh);
        super.onStop();
    }
}
