package local.phonemirror.viewer;

import android.hardware.usb.UsbManager;
import local.phonemirror.shared.UsbPreset;

import android.Manifest;
import android.app.Activity;
import android.app.AlertDialog;
import android.content.ActivityNotFoundException;
import android.content.Intent;
import android.content.pm.PackageManager;
import android.content.res.ColorStateList;
import android.graphics.Bitmap;
import android.graphics.Color;
import android.graphics.Typeface;
import android.graphics.drawable.ColorDrawable;
import android.graphics.drawable.Drawable;
import android.graphics.drawable.GradientDrawable;
import android.graphics.drawable.InsetDrawable;
import android.graphics.drawable.StateListDrawable;
import android.net.Uri;
import android.os.Bundle;
import android.text.InputType;
import android.view.Gravity;
import android.view.View;
import android.view.ViewGroup;
import android.widget.*;
import java.io.File;
import java.util.ArrayList;
import java.util.concurrent.ExecutorService;
import java.util.concurrent.Executors;

public final class LayoutActivity extends Activity {
    private static final String PROJECT_URL = "https://github.com/Misaka-Ahoge/Keyboard-and-mouse-simulate-a-touchscreen";
    private static final String QQ_GROUP = "1135794721";
    private static final int IMPORT = 1, IMAGE = 2, EXPORT = 3, BLUETOOTH = 4;
    private static final int INK = 0xffeaf0fb, MUTED = 0xffa5b8d4, BG = 0xff0e1625;
    private static final int SELECTED = 0xff345ead, INCOMPLETE = 0xffa93242, NORMAL = 0xff27364d;
    private static final String[] ROTATIONS = {"未设置", "0 · 竖屏", "1 · 横屏", "2 · 倒置", "3 · 横屏反向"};
    private static final String DRAFT = ".draft";
    private static final ExecutorService io = Executors.newSingleThreadExecutor();
    private LayoutFiles files;
    private LayoutCanvas canvas;
    private TextView status, description, boardStatus;
    private LinearLayout tools;
    private Keymap map;
    private Bitmap picture;
    private String name = "未命名配置";
    private int tab, selected = -1;
    private boolean editCameraStart;
    private boolean placingAction;
    private boolean movingJoystick;
    private boolean working, writing, destroyed;
    private Button boardButton, usbButton;
    private final Button[] sections = new Button[3];
    private BoardWriter writer;
    private byte[] pending;
    private PopupWindow rateHelpPopup;

    @Override public void onCreate(Bundle state) {
        super.onCreate(state);
        files = new LayoutFiles(new File(getFilesDir(), "keymaps"), getContentResolver());
        writer = new BoardWriter(this, (text, active) -> {
            writing = active;
            setEditingEnabled(!active);
            boardButton.setText(active ? "取消蓝牙写入" : "写入第 2 块板");
            boardStatus.setText(text);
        });
        if (state != null) {
            name = state.getString("name", name);
            tab = state.getInt("tab");
            selected = state.getInt("selected", -1);
            editCameraStart = state.getBoolean("editCameraStart");
        } else name = getPreferences(0).getString("layout-name", name);
        build();
        loadAsync(() -> files.exists(DRAFT) ? files.load(DRAFT) : null, name);
    }
    private int dp(int size) { return Math.round(size * getResources().getDisplayMetrics().density); }
    private LinearLayout column() {
        LinearLayout box = new LinearLayout(this); box.setOrientation(LinearLayout.VERTICAL); return box;
    }
    private TextView text(String value, int size, int color) {
        TextView label = new TextView(this); label.setText(value); label.setTextSize(size); label.setTextColor(color); return label;
    }
    private Button button(LinearLayout parent, String value, Runnable action) {
        Button button = new Button(this); button.setText(value); button.setAllCaps(false);
        button.setOnClickListener(v -> action.run()); parent.addView(button); return button;
    }
    private void feedback(String message) { status.setText(message); }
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
    private void build() {
        ScrollView scroll = new ScrollView(this); scroll.setFillViewport(true); scroll.setBackgroundColor(BG);
        LinearLayout page = column(); page.setPadding(dp(14), dp(10), dp(14), dp(14)); scroll.addView(page);
        page.setOnApplyWindowInsetsListener((view, insets) -> {
            var edges = insets.getInsets(android.view.WindowInsets.Type.systemBars() | android.view.WindowInsets.Type.displayCutout());
            view.setPadding(dp(14)+edges.left, dp(10)+edges.top, dp(14)+edges.right, dp(14)+edges.bottom);
            return insets;
        });
        setContentView(scroll);
        LinearLayout title = new LinearLayout(this);
        page.addView(title);
        TextView heading = text("键鼠映射配置", 24, INK); heading.setTypeface(Typeface.DEFAULT, Typeface.BOLD); title.addView(heading);
        button(title, "项目来源", this::showProjectInfo);
        description = text("从截图新建，或者打开已有的映射 JSON。", 14, MUTED); page.addView(description);
        LinearLayout filesBar = new LinearLayout(this); page.addView(filesBar);
        compact(filesBar, "打开", this::openMenu);
        compact(filesBar, "导入截图", () -> choose(IMAGE, "image/*"));
        compact(filesBar, "保存 / 导出", this::saveMenu);
        status = text("先截一张游戏画面，再点「导入截图」。", 14, MUTED);
        status.setAccessibilityLiveRegion(View.ACCESSIBILITY_LIVE_REGION_POLITE); page.addView(status);
        LinearLayout work = new LinearLayout(this);
        boolean wide = getResources().getConfiguration().screenWidthDp >= 760;
        work.setOrientation(wide ? LinearLayout.HORIZONTAL : LinearLayout.VERTICAL); page.addView(work);
        canvas = new LayoutCanvas(this, newlyPlaced -> {
            if (newlyPlaced >= 0) selected = map.orderNewPlacement(newlyPlaced);
            changed();
            refresh();
        });
        int canvasHeight = getResources().getConfiguration().screenHeightDp < 470 ? 210 : 325;
        work.addView(canvas, wide ? new LinearLayout.LayoutParams(0, dp(440), 1)
                : new LinearLayout.LayoutParams(-1, dp(canvasHeight)));
        LinearLayout panel = column();
        if (wide) panel.setPadding(dp(12), 0, 0, 0);
        work.addView(panel, new LinearLayout.LayoutParams(wide ? dp(330) : -1, -2));
        LinearLayout switches = new LinearLayout(this); panel.addView(switches);
        sections[0] = compact(switches, "摇杆", () -> tool(0));
        sections[1] = compact(switches, "视角", () -> tool(1));
        sections[2] = compact(switches, "动作", () -> tool(2));
        tools = column(); panel.addView(tools);
        boardButton = button(panel, "写入第 2 块板", this::startWrite);
        usbButton = button(panel, "板 2 USB 编号（VID / PID）", this::chooseUsbPreset);
        boardStatus = text("", 14, MUTED);
        boardStatus.setAccessibilityLiveRegion(View.ACCESSIBILITY_LIVE_REGION_POLITE);
        panel.addView(boardStatus);
        refresh();
    }
    private Button compact(LinearLayout row, String title, Runnable action) {
        Button b = button(row, title, action); b.setLayoutParams(new LinearLayout.LayoutParams(0, -2, 1));
        return b;
    }
    private GradientDrawable buttonShape(int color) {
        GradientDrawable shape = new GradientDrawable();
        shape.setShape(GradientDrawable.RECTANGLE);
        shape.setCornerRadius(dp(2));
        shape.setColor(color);
        return shape;
    }
    private static int pressedButtonColor(int color) {
        int r = Color.red(color), g = Color.green(color), b = Color.blue(color);
        return Color.rgb(
                Math.min(255, Math.round(r + (255 - r) * .14f)),
                Math.min(255, Math.round(g + (255 - g) * .14f)),
                Math.min(255, Math.round(b + (255 - b) * .14f)));
    }
    private Drawable buttonBackground(int color) {
        StateListDrawable states = new StateListDrawable();
        states.addState(new int[] {-android.R.attr.state_enabled}, buttonShape(BG));
        states.addState(new int[] {android.R.attr.state_pressed}, buttonShape(pressedButtonColor(color)));
        states.addState(new int[] {}, buttonShape(color));
        return new InsetDrawable(states, dp(4), dp(6), dp(4), dp(6));
    }
    private void styleButton(Button button, boolean selected, boolean missing) {
        button.setSelected(selected);
        int color = missing ? INCOMPLETE : selected ? SELECTED : NORMAL;
        // Rebuildable platform buttons can lose a background tint on this theme,
        // so set an explicit state-list background instead of tinting the default one.
        button.setBackgroundTintList(null);
        button.setBackground(buttonBackground(color));
        button.setPadding(dp(12), dp(10), dp(12), dp(10));
        button.refreshDrawableState();
        button.setTextColor(new ColorStateList(
                new int[][] {{-android.R.attr.state_enabled}, {}}, new int[] {MUTED, INK}));
    }
    private void tool(int value) { if (!working && !writing) { tab = value; placingAction = false; movingJoystick = false; refresh(); } }
    private void refresh() {
        dismissTouchRateHelp();
        tools.removeAllViews();
        boardButton.setEnabled(writing || map != null);
        for (int i = 0; i < sections.length; i++) styleButton(sections[i], tab == i, false);
        if (map == null) return;
        if (selected >= map.actions.size()) selected = -1;
        canvas.model(map, picture);
        boolean editingStart = editCameraStart || !map.cameraBoundsEnabled;
        int canvasTool = tab;
        if (tab == 1) canvasTool = editingStart ? LayoutCanvas.CAMERA_START : LayoutCanvas.CAMERA_BOUNDS;
        canvas.tool(canvasTool, selected, placingAction, movingJoystick);
        description.setText(name + "  ·  " + map.width + " × " + map.height);
        styleButton(button(tools, "触控方向 · " + ROTATIONS[map.rotation + 1], this::rotation),
                false, map.rotation < 0);
        if (tab != 1 && map.cameraStart == null) {
            styleButton(button(tools, "视角起点范围 · 未设置", this::openCameraStart), false, true);
        }
        switch (tab) {
            case 0 -> {
                styleButton(button(tools, movingJoystick ? "移动摇杆 · 开" : "移动摇杆 · 关", () -> {
                    movingJoystick = !movingJoystick;
                    feedback(movingJoystick ? "移动摇杆已打开：在画面上点按或拖动中心。" : "移动摇杆已关闭。");
                    refresh();
                }), movingJoystick, false);
                tools.addView(text(movingJoystick
                        ? "在画面上点按或拖动以移动摇杆中心；再次点击按钮关闭。"
                        : "摇杆位置已锁定；点“移动摇杆”打开后再调整。", 14, INK));
                LinearLayout keys = new LinearLayout(this); tools.addView(keys);
                String[] labels = {"上", "左", "下", "右"};
                for (int i = 0; i < 4; i++) {
                    final int index = i;
                    compact(keys, labels[i] + " " + Keymap.keyLabel(map.directions[i]), () -> chooseKey(index, -1));
                }
                button(tools, "摇杆半径（%） · " + readable(map.radius * 100), () ->
                        number("摇杆半径（%）", map.radius * 100, .5, 45, v -> {
                            map.radius = v / 100;
                            double r = map.radius * Math.min(map.width, map.height);
                            map.x = Math.max(r/map.width, Math.min(1-r/map.width, map.x));
                            map.y = Math.max(r/map.height, Math.min(1-r/map.height, map.y));
                        }));
                button(tools, "奔跑键 · " + Keymap.keyLabel(map.sprintKey), this::chooseSprintKey);
                button(tools, "奔跑额外距离（%） · " + readable(map.sprintExtra * 100), () ->
                        number("奔跑额外距离（%）", map.sprintExtra * 100, 0, 100,
                                v -> map.sprintExtra = v / 100));
                button(tools, "摇杆随机起点范围（%） · " + readable(map.joystickStart), () ->
                        number("摇杆随机起点范围（%）", map.joystickStart, 0, 90, v -> map.joystickStart = v));
                button(tools, "摇杆终点随机范围（%） · " + readable(map.joystickEnd), () ->
                        number("摇杆终点随机范围（%）", map.joystickEnd, 0, 90, v -> map.joystickEnd = v));
                tools.addView(text("黄色虚线圈表示随机起点范围，也是本次摇杆范围的中心；设为 0 时从配置中心起步。终点随机按摇杆半径向内缩短。", 12, MUTED));
                button(tools, "途中扰动角度（°） · " + map.joystickAngle, () ->
                        number("途中扰动角度（°）", map.joystickAngle, 0, 30, v -> map.joystickAngle = (int) Math.round(v)));
                button(tools, "途中扰动幅度（%） · " + map.joystickAmplitude, () ->
                        number("途中扰动幅度（%）", map.joystickAmplitude, 0, 30, v -> map.joystickAmplitude = (int) Math.round(v)));
                button(tools, "途中扰动间隔 · " + interval(map.joystickIntervalLow, map.joystickIntervalHigh) + " ms",
                        () -> interval("途中扰动间隔（毫秒）", map.joystickIntervalLow, map.joystickIntervalHigh, 10, 500,
                                (low, high) -> { map.joystickIntervalLow = low; map.joystickIntervalHigh = high; }));
                button(tools, "终点扰动角度（°） · " + map.joystickHoldAngle, () ->
                        number("终点扰动角度（°）", map.joystickHoldAngle, 0, 30, v -> map.joystickHoldAngle = (int) Math.round(v)));
                button(tools, "终点扰动幅度（%） · " + map.joystickHoldAmplitude, () ->
                        number("终点扰动幅度（%）", map.joystickHoldAmplitude, 0, 30, v -> map.joystickHoldAmplitude = (int) Math.round(v)));
                button(tools, "终点扰动间隔 · " + interval(map.joystickHoldIntervalLow, map.joystickHoldIntervalHigh) + " ms",
                        () -> interval("终点扰动间隔（毫秒）", map.joystickHoldIntervalLow, map.joystickHoldIntervalHigh, 10, 500,
                                (low, high) -> { map.joystickHoldIntervalLow = low; map.joystickHoldIntervalHigh = high; }));
                button(tools, "转向过渡 · " + interval(map.turnDurationLow, map.turnDurationHigh) + " ms",
                        () -> interval("转向过渡（毫秒）", map.turnDurationLow, map.turnDurationHigh, 0, 500,
                                (low, high) -> { map.turnDurationLow = low; map.turnDurationHigh = high; }));
                button(tools, "光标启停键 · " + Keymap.keyLabel(map.cursorToggle), () -> chooseCursorToggle());
            }
            case 1 -> {
                styleButton(button(tools, "滑动边界" + (map.cameraBoundsEnabled ? " · 开" : " · 关"), () -> {
                    map.cameraBoundsEnabled = !map.cameraBoundsEnabled;
                    editCameraStart = !map.cameraBoundsEnabled;
                    changed();
                    refresh();
                }),
                        map.cameraBoundsEnabled, false);
                LinearLayout regions = new LinearLayout(this);
                tools.addView(regions);
                if (map.cameraBoundsEnabled) {
                    styleButton(compact(regions, "编辑滑动边界", () -> editCameraStart(false)), !editingStart, false);
                }
                styleButton(compact(regions, map.cameraStart == null ? "起点范围 · 未设置" : "编辑起点范围",
                        this::openCameraStart), editingStart, map.cameraStart == null);
                String instructions = "在画面上拖出蓝框，限定视角滑动的边界。";
                if (editingStart) {
                    instructions = map.cameraBoundsEnabled
                            ? "在蓝框内拖出黄色起点范围。每次开始滑动时会在黄框内选点。"
                            : "在蓝色参考框内拖出黄色起点范围。边界关闭时，蓝框只用于定位起点。";
                }
                tools.addView(text(instructions, 14, INK));
                button(tools, "水平灵敏度 · " + readable(map.gainX), () -> number("水平灵敏度", map.gainX, .1, 8, v -> map.gainX = v));
                button(tools, "垂直灵敏度 · " + readable(map.gainY), () -> number("垂直灵敏度", map.gainY, .1, 8, v -> map.gainY = v));
                button(tools, "停止后松开 · " + interval(map.cameraIdleLow, map.cameraIdleHigh) + " ms",
                        () -> interval("停止后松开（毫秒）", map.cameraIdleLow, map.cameraIdleHigh, 16, 2000,
                                (low, high) -> { map.cameraIdleLow = low; map.cameraIdleHigh = high; }));
                LinearLayout rateRow = new LinearLayout(this);
                rateRow.setGravity(Gravity.CENTER_VERTICAL);
                compact(rateRow, "触点移动上报频率 · " + map.touchRateHz + " Hz", this::chooseTouchRate);
                TextView rateHelp = text("?", 14, INK);
                rateHelp.setGravity(Gravity.CENTER);
                rateHelp.setContentDescription("触点移动上报频率说明");
                rateHelp.setFocusable(true);
                GradientDrawable circle = new GradientDrawable();
                circle.setShape(GradientDrawable.OVAL);
                circle.setColor(Color.TRANSPARENT);
                circle.setStroke(dp(1), MUTED);
                rateHelp.setBackground(circle);
                rateHelp.setOnClickListener(this::showTouchRateHelp);
                LinearLayout.LayoutParams helpSize = new LinearLayout.LayoutParams(dp(32), dp(32));
                helpSize.setMargins(dp(6), 0, 0, 0);
                rateRow.addView(rateHelp, helpSize);
                tools.addView(rateRow);
                tools.addView(text("有误触时开启滑动边界。视角起点范围必须设置。", 12, MUTED));
            }
            case 2 -> {
                if (placingAction) tools.addView(text("在画面上点按或拖动以放置/移动触点；再次点击按钮关闭。", 14, INK));
                button(tools, selected < 0 ? "选取动作（" + map.actions.size() + "）" : "当前动作 · " + actionLabel(selected),
                        this::selectAction);
                LinearLayout row = new LinearLayout(this); tools.addView(row);
                compact(row, "添加按键", () -> {
                    if (map.actions.size() >= Keymap.MAX_ACTIONS) { feedback("动作数量已达上限。"); return; }
                    chooseKey(-1, -1);
                });
                if (selected >= 0) {
                    Keymap.Action action = map.actions.get(selected);
                    button(tools, "动作功能 · " + ruleLabel(action), () -> chooseRule(action));
                    if (map.multiplePoints(action.key)) {
                        Keymap.TapGap gap = map.tapGap(action.key);
                        String mode = gap.low() == gap.high() ? "固定 " : "随机 ";
                        button(tools, "同键触点间隔 · " + mode + interval(gap.low(), gap.high()) + " ms",
                                () -> editTapGap(action.key, gap));
                    }
                    String moveLabel = action.placed
                            ? (placingAction ? "移动触点 · 开" : "移动触点 · 关")
                            : (placingAction ? "放置触点 · 开" : "放置触点");
                    styleButton(button(tools, moveLabel, () -> {
                        placingAction = !placingAction;
                        if (placingAction) feedback(action.placed
                                ? "移动触点已打开：在画面上点按或拖动触点。"
                                : "放置触点已打开：在画面上点按或拖动放置位置。");
                        else feedback(action.placed ? "移动触点已关闭。" : "放置触点已关闭。");
                        refresh();
                    }), placingAction, false);
                    if (action.placed) {
                        button(tools, "点击范围 · " + readable(action.radiusMm) + " mm", () ->
                                number("点击范围半径（毫米，0=单点）", action.radiusMm, 0, 10, v -> action.radiusMm = v));
                        button(tools, "移除触点", () -> removeTouchPoint(action));
                    }
                    compact(row, "改键", () -> chooseKey(-1, selected));
                    compact(row, "删除", () -> new AlertDialog.Builder(this).setTitle("删除选中动作？")
                            .setMessage("将从当前草稿移除「" + actionLabel(selected) + "」及宏中引用它的步骤。已保存文件不受影响。")
                            .setNegativeButton("取消", null).setPositiveButton("删除", (d, w) -> {
                                moveCursorRuleToSibling(action);
                                map.actions.remove(selected);
                                map.removeUnusedTapGaps();
                                for (Keymap.Action binding : map.actions) {
                                    binding.steps.removeIf(step -> step == selected);
                                    binding.steps.replaceAll(step -> step > selected ? step - 1 : step);
                                    if (binding.ruleType == 8 && binding.steps.isEmpty()) binding.ruleType = 0;
                                }
                                selected = -1; placingAction = false; changed(); refresh();
                            }).show());
                }
            }
        }
    }
    private void editCameraStart(boolean enabled) {
        editCameraStart = enabled;
        refresh();
    }
    private void openCameraStart() {
        tab = 1;
        editCameraStart(true);
    }
    private static String readable(double n) { return java.math.BigDecimal.valueOf(n).setScale(3, java.math.RoundingMode.HALF_UP).stripTrailingZeros().toPlainString(); }
    private static String interval(double low, double high) {
        return readable(low) + (low == high ? "" : "–" + readable(high));
    }
    private void rotation() {
        new AlertDialog.Builder(this).setTitle("触控方向").setSingleChoiceItems(ROTATIONS, map.rotation+1,
                (d, index) -> { map.rotation = index-1; d.dismiss(); changed(); refresh(); }).setNegativeButton("取消", null).show();
    }
    private void number(String title, double value, double min, double max, java.util.function.DoubleConsumer change) {
        EditText field = new EditText(this); field.setInputType(InputType.TYPE_CLASS_NUMBER | InputType.TYPE_NUMBER_FLAG_DECIMAL);
        field.setText(readable(value)); field.selectAll();
        AlertDialog dialog = new AlertDialog.Builder(this).setTitle(title).setMessage(readable(min) + "–" + readable(max))
                .setView(field).setNegativeButton("取消", null).setPositiveButton("确定", null).show();
        dialog.getButton(AlertDialog.BUTTON_POSITIVE).setOnClickListener(v -> {
            double n;
            try { n = Double.parseDouble(field.getText().toString()); } catch (NumberFormatException e) { n = Double.NaN; }
            if (!(n >= min && n <= max)) { field.setError("请输入范围内的数字。"); return; }
            change.accept(n); changed(); refresh(); dialog.dismiss();
        });
    }
    private void interval(String title, double low, double high, double min, double max,
                          java.util.function.BiConsumer<Double, Double> change) {
        LinearLayout fields = new LinearLayout(this);
        EditText first = new EditText(this); first.setInputType(InputType.TYPE_CLASS_NUMBER | InputType.TYPE_NUMBER_FLAG_DECIMAL);
        EditText second = new EditText(this); second.setInputType(InputType.TYPE_CLASS_NUMBER | InputType.TYPE_NUMBER_FLAG_DECIMAL);
        first.setHint("最小"); second.setHint("最大"); first.setText(readable(low)); second.setText(readable(high));
        fields.addView(first, new LinearLayout.LayoutParams(0, -2, 1)); fields.addView(second, new LinearLayout.LayoutParams(0, -2, 1));
        AlertDialog dialog = new AlertDialog.Builder(this).setTitle(title).setMessage(readable(min) + "–" + readable(max))
                .setView(fields).setNegativeButton("取消", null).setPositiveButton("确定", null).show();
        dialog.getButton(AlertDialog.BUTTON_POSITIVE).setOnClickListener(v -> {
            try {
                double a = Double.parseDouble(first.getText().toString()), b = Double.parseDouble(second.getText().toString());
                if (!(a >= min && b >= a && b <= max)) throw new NumberFormatException();
                change.accept(a, b); changed(); refresh(); dialog.dismiss();
            } catch (NumberFormatException e) { second.setError("请输入有效范围。"); }
        });
    }
    private void editTapGap(String key, Keymap.TapGap gap) {
        LinearLayout box = new LinearLayout(this);
        box.setOrientation(LinearLayout.VERTICAL);
        box.setPadding(dp(20), 0, dp(20), 0);
        android.widget.RadioGroup modes = new android.widget.RadioGroup(this);
        modes.setOrientation(LinearLayout.HORIZONTAL);
        android.widget.RadioButton fixed = new android.widget.RadioButton(this);
        android.widget.RadioButton random = new android.widget.RadioButton(this);
        fixed.setText("固定值");
        random.setText("随机范围");
        modes.addView(fixed);
        modes.addView(random);
        box.addView(modes);
        LinearLayout fields = new LinearLayout(this);
        box.addView(fields);
        EditText low = new EditText(this), high = new EditText(this);
        for (EditText field : new EditText[]{low, high}) {
            field.setInputType(InputType.TYPE_CLASS_NUMBER);
            field.setSelectAllOnFocus(true);
            fields.addView(field, new LinearLayout.LayoutParams(0, -2, 1));
        }
        low.setText(String.valueOf(gap.low()));
        high.setText(String.valueOf(gap.high()));
        high.setHint("最大值");
        high.setContentDescription("最大间隔（毫秒）");
        modes.setOnCheckedChangeListener((group, id) -> {
            boolean range = id == random.getId();
            low.setHint(range ? "最小值" : "固定值");
            low.setContentDescription(range ? "最小间隔（毫秒）" : "固定间隔（毫秒）");
            high.setVisibility(range ? View.VISIBLE : View.GONE);
            high.setError(null);
        });
        modes.check(gap.low() == gap.high() ? fixed.getId() : random.getId());
        AlertDialog dialog = new AlertDialog.Builder(this)
                .setTitle(Keymap.keyLabel(key) + " · 同键触点间隔")
                .setMessage("从上一个触点抬起到下一个按下，范围 10–5000 毫秒。随机模式下每次重新取值。")
                .setView(box).setNegativeButton("取消", null).setPositiveButton("确定", null).show();
        dialog.getButton(AlertDialog.BUTTON_POSITIVE).setOnClickListener(v -> {
            int a, b;
            try { a = Integer.parseInt(low.getText().toString()); }
            catch (NumberFormatException error) { a = 0; }
            if (a < 10 || a > 5000) { low.setError("请输入 10–5000 的整数。"); return; }
            b = a;
            if (random.isChecked()) {
                try { b = Integer.parseInt(high.getText().toString()); }
                catch (NumberFormatException error) { b = 0; }
                if (b <= a || b > 5000) { high.setError("最大值须大于最小值且不超过 5000。"); return; }
            }
            map.setTapGap(key, new Keymap.TapGap(a, b));
            changed(); refresh(); dialog.dismiss();
        });
    }
    private String actionLabel(int index) {
        Keymap.Action action = map.actions.get(index);
        return (index + 1) + " · " + Keymap.keyLabel(action.key) + (action.placed ? "" : "（未放置）");
    }
    private int cursorRule(String key) {
        int rule = 0;
        for (Keymap.Action action : map.actions)
            if (action.key.equals(key) && action.ruleType <= 3) rule |= action.ruleType;
        return rule;
    }
    private void setCursorRule(Keymap.Action action, int rule) {
        for (Keymap.Action binding : map.actions)
            if (binding.key.equals(action.key) && binding.ruleType <= 3) binding.ruleType = 0;
        action.ruleType = rule;
    }
    private void moveCursorRuleToSibling(Keymap.Action action) {
        if (action.ruleType == 0 || action.ruleType > 3) return;
        for (Keymap.Action binding : map.actions) {
            if (binding != action && binding.key.equals(action.key)) {
                binding.ruleType |= action.ruleType;
                action.ruleType = 0;
                return;
            }
        }
    }
    private void removeTouchPoint(Keymap.Action action) {
        String reason = map.touchRemovalBlock(action);
        if (reason != null) {
            feedback(reason);
            return;
        }
        new AlertDialog.Builder(this).setTitle("移除触点？")
                .setMessage("将移除「" + actionLabel(selected) + "」在画面上的触点，保留该按键与光标功能。")
                .setNegativeButton("取消", null).setPositiveButton("移除", (d, w) -> {
                    action.placed = false;
                    placingAction = false;
                    changed(); refresh();
                }).show();
    }
    private String ruleLabel(Keymap.Action action) {
        return switch (action.ruleType >= 4 ? action.ruleType : cursorRule(action.key)) {
            case 1 -> "呼出鼠标";
            case 2 -> "隐藏鼠标";
            case 3 -> "呼出 / 隐藏鼠标";
            case 4 -> "连点 " + interval(action.gapLow, action.gapHigh) + " ms";
            case 8 -> "宏 " + action.steps.size() + " 步";
            case 16 -> "鼠标控制触点";
            default -> action.placed ? "普通触控" : "未设置";
        };
    }
    private void chooseRule(Keymap.Action action) {
        boolean unique = map.actions.stream().filter(other -> other.key.equals(action.key)).count() == 1;
        ArrayList<String> labels = new ArrayList<>(java.util.List.of(
                action.placed ? "普通触控" : "无动作", "呼出鼠标", "隐藏鼠标", "呼出 / 隐藏鼠标"));
        if (unique && action.placed) labels.add("连点");
        if (unique) labels.add("宏");
        if (unique && action.placed) labels.add("鼠标控制触点");
        String current = action.ruleType == 4 ? "连点" : action.ruleType == 8 ? "宏" :
                action.ruleType == 16 ? "鼠标控制触点" : labels.get(cursorRule(action.key));
        int checked = labels.indexOf(current);
        new AlertDialog.Builder(this).setTitle("动作功能").setSingleChoiceItems(labels.toArray(String[]::new), checked, (dialog, which) -> {
            dialog.dismiss();
            if (labels.get(which).equals("连点")) {
                interval("连点间隔（毫秒）", action.gapLow, action.gapHigh, 10, 5000,
                        (a, b) -> { action.ruleType = 4; action.gapLow = a; action.gapHigh = b; });
            } else if (labels.get(which).equals("宏")) {
                chooseMacroSteps(action);
            } else if (labels.get(which).equals("鼠标控制触点")) {
                action.ruleType = 16;
                changed(); refresh();
            } else { setCursorRule(action, which); changed(); refresh(); }
        }).setNegativeButton("取消", null).show();
    }
    private void chooseMacroSteps(Keymap.Action action) {
        EditText field = new EditText(this);
        field.setSingleLine(); field.setHint("例如 1,2,3");
        if (!action.steps.isEmpty()) field.setText(action.steps.stream().map(i -> String.valueOf(i + 1)).collect(java.util.stream.Collectors.joining(",")));
        AlertDialog dialog = new AlertDialog.Builder(this).setTitle("宏动作顺序")
                .setMessage("填写 1–12 个动作编号，从 1 开始，用逗号分隔。")
                .setView(field).setNegativeButton("取消", null).setPositiveButton("下一步", null).show();
        dialog.getButton(AlertDialog.BUTTON_POSITIVE).setOnClickListener(v -> {
                    try {
                        ArrayList<Integer> steps = new ArrayList<>();
                        for (String value : field.getText().toString().split("[,，]", -1)) {
                            int index = Integer.parseInt(value.trim()) - 1;
                            if (index < 0 || index >= map.actions.size() || !map.actions.get(index).placed)
                                throw new NumberFormatException();
                            steps.add(index);
                        }
                        if (steps.size() > 12) throw new NumberFormatException();
                        dialog.dismiss();
                        interval("宏间隔（毫秒）", action.gapLow, action.gapHigh, 10, 5000,
                                (a, b) -> {
                                    action.ruleType = 8; action.gapLow = a; action.gapHigh = b;
                                    action.steps.clear(); action.steps.addAll(steps);
                                });
                    } catch (NumberFormatException error) { field.setError("请输入画面上已有的动作编号，最多 12 个。"); }
                });
    }
    private void selectAction() {
        String[] names = new String[map.actions.size()];
        for (int i = 0; i < names.length; i++) names[i] = actionLabel(i);
        if (names.length == 0) { feedback("请先添加按键。"); return; }
        new AlertDialog.Builder(this).setTitle("选择动作").setItems(names, (d, i) -> {
            selected = i; placingAction = false; refresh();
        }).show();
    }
    private void chooseKey(int direction, int action) {
        ArrayList<String> available = new ArrayList<>(Keymap.KEYS.keySet());
        available.remove(map.cursorToggle);
        if (direction >= 0) {
            available.removeIf(k -> k.startsWith("Mouse"));
            for (Keymap.Action binding : map.actions) available.remove(binding.key);
            available.remove(map.sprintKey);
        } else {
            for (int i = 0; i < map.actions.size(); i++) {
                if (i == action) continue;
                Keymap.Action binding = map.actions.get(i);
                if (binding.ruleType >= 4 || action >= 0 && map.actions.get(action).ruleType >= 4)
                    available.remove(binding.key);
            }
        }
        for (int i=0; i<4; i++) if (i != direction) available.remove(map.directions[i]);
        // Repeating an action key is allowed; its placements are tapped in list order.
        if (available.isEmpty()) { feedback("没有可用按键，请先删除一个动作。"); return; }
        String[] labels = available.stream().map(Keymap::keyLabel).toArray(String[]::new);
        new AlertDialog.Builder(this).setTitle("选择按键").setItems(labels, (d, index) -> {
            String key = available.get(index);
            if (direction >= 0) map.directions[direction] = key;
            else if (action >= 0) {
                Keymap.Action binding = map.actions.get(action);
                if (!binding.key.equals(key)) {
                    moveCursorRuleToSibling(binding);
                    binding.key = key;
                    map.removeUnusedTapGaps();
                    if (binding.ruleType <= 3) setCursorRule(binding, cursorRule(key) | binding.ruleType);
                }
            } else { selected = map.actions.size(); map.actions.add(new Keymap.Action(key)); }
            placingAction = false;
            changed(); refresh();
        }).show();
    }
    private void chooseSprintKey() {
        ArrayList<String> available = new ArrayList<>(Keymap.KEYS.keySet());
        available.removeIf(k -> k.startsWith("Mouse"));
        available.remove(map.cursorToggle);
        for (String direction : map.directions) available.remove(direction);
        new AlertDialog.Builder(this).setTitle("选择奔跑键")
                .setItems(available.stream().map(Keymap::keyLabel).toArray(String[]::new), (d, index) -> {
                    map.sprintKey = available.get(index); changed(); refresh();
        }).show();
    }
    private void chooseTouchRate() {
        int[] rates = {125, 250, 500, 1000};
        String[] labels = {"125 Hz", "250 Hz", "500 Hz", "1000 Hz（原有）"};
        int checked = 0;
        for (int i = 0; i < rates.length; i++) if (rates[i] == map.touchRateHz) checked = i;
        new AlertDialog.Builder(this).setTitle("触点移动上报频率")
                .setSingleChoiceItems(labels, checked, (dialog, which) -> {
                    map.touchRateHz = rates[which];
                    dialog.dismiss();
                    changed(); refresh();
                }).setNegativeButton("取消", null).show();
    }
    private void showTouchRateHelp(View anchor) {
        if (rateHelpPopup != null && rateHelpPopup.isShowing()) {
            rateHelpPopup.dismiss();
            return;
        }
        TextView message = text("如果长时间操作后转向逐渐变卡或不顺滑，就调低。如果想要高鼠标回报率，那么请在感觉卡顿时同时松开所有按键以及停止鼠标滑动，一瞬间即可。", 14, INK);
        int pad = dp(12);
        message.setPadding(pad, pad, pad, pad);
        message.setLineSpacing(0, 1.15f);
        GradientDrawable bubble = new GradientDrawable();
        bubble.setColor(NORMAL);
        bubble.setCornerRadius(dp(10));
        message.setBackground(bubble);
        int width = Math.min(dp(320), getResources().getDisplayMetrics().widthPixels - dp(32));
        PopupWindow popup = new PopupWindow(message, width, ViewGroup.LayoutParams.WRAP_CONTENT, true);
        message.setOnClickListener(view -> popup.dismiss());
        popup.setOutsideTouchable(true);
        popup.setFocusable(true);
        popup.setBackgroundDrawable(new ColorDrawable(Color.TRANSPARENT));
        popup.setOnDismissListener(() -> {
            if (rateHelpPopup == popup) rateHelpPopup = null;
        });
        rateHelpPopup = popup;
        int[] location = new int[2];
        anchor.getLocationOnScreen(location);
        int margin = dp(8);
        int offset = Math.min(0, getResources().getDisplayMetrics().widthPixels - location[0] - width - margin);
        popup.showAsDropDown(anchor, offset, dp(4));
    }
    private void dismissTouchRateHelp() {
        if (rateHelpPopup != null) {
            if (rateHelpPopup.isShowing()) rateHelpPopup.dismiss();
            rateHelpPopup = null;
        }
    }
    private void chooseCursorToggle() {
        ArrayList<String> available = new ArrayList<>(Keymap.KEYS.keySet());
        available.removeIf(k -> Keymap.KEYS.get(k) >= 0xA0);
        for (String direction : map.directions) available.remove(direction);
        for (Keymap.Action action : map.actions) available.remove(action.key);
        available.remove(map.sprintKey);
        new AlertDialog.Builder(this).setTitle("选择光标启停键")
                .setItems(available.stream().map(Keymap::keyLabel).toArray(String[]::new), (d, index) -> {
                    map.cursorToggle = available.get(index); changed(); refresh();
                }).show();
    }
    private void changed() { feedback("草稿已修改。选择「保存 / 导出」可保留一份配置。"); }
    private void openMenu() {
        if (working || writing) return;
        String[] named = files.names();
        String[] choices = new String[named.length + 1];
        choices[0] = "从文件导入 JSON";
        System.arraycopy(named, 0, choices, 1, named.length);
        new AlertDialog.Builder(this).setTitle("打开映射配置").setItems(choices, (d, i) -> {
            Runnable open = i == 0 ? () -> choose(IMPORT, "*/*") : () -> loadAsync(() -> files.load(named[i-1]), named[i-1]);
            if (map == null) open.run(); else new AlertDialog.Builder(this).setTitle("打开另一份配置？")
                    .setMessage("会替换当前草稿。若要保留当前修改，请先保存。")
                    .setNegativeButton("取消", null).setPositiveButton("继续", (a,b) -> open.run()).show();
        }).show();
    }
    private void choose(int request, String mime) {
        if (working || writing) return;
        Intent intent = new Intent(request == EXPORT ? Intent.ACTION_CREATE_DOCUMENT : Intent.ACTION_OPEN_DOCUMENT);
        intent.addCategory(Intent.CATEGORY_OPENABLE); intent.setType(mime);
        if (request == EXPORT) intent.putExtra(Intent.EXTRA_TITLE, name.endsWith(".json") ? name : name + ".json");
        startActivityForResult(intent, request);
    }
    private void saveMenu() {
        if (map == null) { feedback("请先打开配置或导入截图。"); return; }
        if (working || writing) return;
        new AlertDialog.Builder(this).setTitle("保存映射").setItems(new String[]{"在此设备保存一份", "导出 JSON 文件"},
                (d, i) -> { if (i == 0) saveName(); else choose(EXPORT, "application/json"); }).show();
    }
    private void saveName() {
        EditText title = new EditText(this); title.setSingleLine(); title.setText(name.replaceFirst("[.]json$", "")); title.selectAll();
        AlertDialog dialog = new AlertDialog.Builder(this).setTitle("配置名称").setView(title)
                .setNegativeButton("取消", null).setPositiveButton("保存", null).show();
        dialog.getButton(AlertDialog.BUTTON_POSITIVE).setOnClickListener(v -> {
            String label = title.getText().toString().trim();
            if (label.isEmpty() || label.length() > 60 || label.startsWith(".") || label.indexOf(47) >= 0 || label.indexOf(92) >= 0 || label.codePoints().anyMatch(Character::isISOControl)) {
                title.setError("请输入 1–60 个字符，不能使用斜杠或以点开头。"); return;
            }
            String filename = label.endsWith(".json") ? label : label + ".json";
            dialog.dismiss();
            Runnable save = () -> {
                Keymap snapshot = map.copy();
                task("正在保存配置…", () -> { files.save(filename, snapshot); return filename; }, saved -> {
                    name = saved; refresh(); feedback("已保存：" + saved); persistDraft();
                }, "无法保存，请检查设备存储。");
            };
            if (files.exists(filename)) new AlertDialog.Builder(this).setTitle("覆盖已保存的配置？")
                    .setMessage("「" + filename + "」将被当前草稿替换。").setNegativeButton("取消", null)
                    .setPositiveButton("覆盖", (a,b) -> save.run()).show();
            else save.run();
        });
    }
    @Override protected void onActivityResult(int request, int result, Intent intent) {
        super.onActivityResult(request, result, intent);
        if (result != RESULT_OK || intent == null || intent.getData() == null) return;
        var uri = intent.getData();
        if (request == IMPORT) loadAsync(() -> files.read(uri), "导入的配置");
        else if (request == IMAGE) task("正在读取截图…", () -> files.image(uri), image -> {
            if (map == null) useImage(image, true);
            else new AlertDialog.Builder(this).setTitle("如何使用这张截图？")
                    .setMessage("保留当前布局适合换底图或改成平板布局；新建会替换当前草稿，已保存文件不受影响。")
                    .setNegativeButton("取消", null).setNeutralButton("新建布局", (d,w) -> useImage(image, true))
                    .setPositiveButton("保留当前布局", (d,w) -> useImage(image, false)).show();
        }, "无法读取截图。请另选一张 PNG 或 JPEG。");
        else if (request == EXPORT && map != null) {
            Keymap snapshot = map.copy();
            task("正在导出…", () -> { files.export(uri, snapshot); return true; }, ok -> feedback("已导出 JSON，可用于备份或在其他设备导入。"),
                    "无法写入所选位置，请更换保存位置。");
        }
    }
    private void useImage(LayoutFiles.Screenshot image, boolean replace) {
        int width = image.bitmap().getWidth(), height = image.bitmap().getHeight();
        placingAction = false;
        movingJoystick = false;
        if (replace) { map = new Keymap(width, height); name = "未命名配置"; selected = -1; }
        else {
            if ((width > height) != (map.width > map.height)) map.rotation = -1;
            map.width = width; map.height = height;
            double r = map.radius * Math.min(width, height);
            map.x = Math.max(r/width, Math.min(1-r/width, map.x));
            map.y = Math.max(r/height, Math.min(1-r/height, map.y));
        }
        float dpi = getResources().getDisplayMetrics().xdpi;
        if (dpi >= 72) map.displayDpi = dpi;
        map.screenshot = image.encoded(); picture = image.bitmap();
        refresh(); feedback("截图已更新。请检查落点与触控方向，再保存或写入板子。"); persistDraft();
    }
    private record Loaded(Keymap map, Bitmap preview) { }
    private void loadAsync(java.util.concurrent.Callable<Keymap> read, String label) {
        task("正在打开配置…", () -> {
            Keymap value = read.call();
            return value == null ? null : new Loaded(value, LayoutFiles.preview(value));
        }, item -> {
            if (item == null) { feedback("先截一张游戏画面，再点「导入截图」。"); return; }
            map = item.map();
            placingAction = false;
            movingJoystick = false;
            float dpi = getResources().getDisplayMetrics().xdpi;
            if (dpi >= 72) map.displayDpi = dpi;
            picture = item.preview(); name = label; refresh();
            feedback(picture != null ? "配置与截图已打开。" : "配置已打开。可导入截图校准落点。");
            persistDraft();
        }, "无法打开配置，请选择有效的映射 JSON。");
    }
    private <T> void task(String progress, java.util.concurrent.Callable<T> operation,
                          java.util.function.Consumer<T> success, String failure) {
        if (working) return;
        working = true; setEditingEnabled(false); feedback(progress);
        io.execute(() -> {
            try { T result = operation.call(); runOnUiThread(() -> endTask(() -> success.accept(result))); }
            catch (Exception e) { runOnUiThread(() -> endTask(() -> feedback(failure))); }
        });
    }
    private void endTask(Runnable result) {
        if (destroyed) return;
        working = false; setEditingEnabled(true); result.run();
    }
    private void setEditingEnabled(boolean enabled) {
        usbButton.setEnabled(enabled);
        boardButton.setEnabled(writing || (enabled && map != null));
        canvas.setEnabled(enabled);
        for (Button section : sections) section.setEnabled(enabled);
        for (int i = 0; i < tools.getChildCount(); i++) setTreeEnabled(tools.getChildAt(i), enabled);
    }
    private static void setTreeEnabled(View view, boolean enabled) {
        view.setEnabled(enabled);
        if (view instanceof android.view.ViewGroup group)
            for (int i = 0; i < group.getChildCount(); i++) setTreeEnabled(group.getChildAt(i), enabled);
    }
    private void persistDraft() {
        if (map == null) return;
        Keymap snapshot = map.copy();
        getPreferences(0).edit().putString("layout-name", name).apply();
        io.execute(() -> {
            try { files.save(DRAFT, snapshot); }
            catch (Exception error) { runOnUiThread(() -> { if (!destroyed) feedback("无法保存草稿，请检查存储空间。"); }); }
        });
    }
    private void chooseUsbPreset() {
        if (working || writing) return;
        UsbPreset[] presets = UsbPreset.values();
        String[] labels = new String[presets.length];
        for (int i = 0; i < presets.length; ++i) labels[i] = presets[i].label;
        UsbManager usb = getSystemService(UsbManager.class);
        if (usb != null) {
            for (var device : usb.getDeviceList().values()) {
                UsbPreset current = UsbPreset.find(device.getVendorId(), device.getProductId());
                if (current != null && "USB Touchscreen".equals(device.getProductName()))
                    labels[current.ordinal()] += "  · 已连接";
            }
        }
        new AlertDialog.Builder(this).setTitle("选择板 2 的 USB 编号")
                .setItems(labels, (dialog, index) -> {
                    UsbPreset preset = presets[index];
                    new AlertDialog.Builder(this).setTitle("写入 " + preset.ids + "？")
                            .setMessage("只修改板 2 的 USB 编号，保留现有映射。需使用板 2 固件 1.5.0 或更高版本。\n\n"
                                    + "长按 BOOT 两秒，点「开始查找」，按提示短按 BOOT 保存。重启板 2 后生效。\n\n"
                                    + "第三方编号仅供兼容性测试。若触控异常，可从这里改回 ESP32-S3。")
                            .setNegativeButton("取消", null)
                            .setPositiveButton("开始查找", (d, w) -> requestWrite(preset.command())).show();
                }).setNegativeButton("取消", null).show();
    }
    private void startWrite() {
        if (writing) { writer.close(); writing = false; setEditingEnabled(true); boardButton.setText("写入第 2 块板"); boardStatus.setText("已停止等待。若已短按 BOOT，请以板上的实际配置为准。"); return; }
        if (working) return;
        if (map == null) { feedback("请先打开配置或导入截图。"); return; }
        boolean missingRotation = map.rotation < 0, missingStart = map.cameraStart == null;
        if (missingRotation || missingStart) {
            String missing = missingRotation && missingStart ? "触控方向、视角起点范围"
                    : missingRotation ? "触控方向" : "视角起点范围";
            new AlertDialog.Builder(this).setTitle("配置还不能写入")
                    .setMessage("请先设置" + missing + "。")
                    .setNegativeButton("关闭", null).setPositiveButton("去设置", (d, w) -> {
                        if (missingRotation) rotation(); else openCameraStart();
                    }).show();
            return;
        }
        final byte[] payload;
        try { payload = map.wire(); }
        catch (org.json.JSONException e) {
            new AlertDialog.Builder(this).setTitle("配置还不能写入").setMessage(e.getMessage())
                    .setPositiveButton("返回修改", null).show();
            return;
        }
        new AlertDialog.Builder(this).setTitle("写入单机配置？")
                .setMessage("这将替换第 2 块板上现有的单机布局。长按已上电板子的 BOOT 两秒，开始连接；收到提示后再短按 BOOT 保存。")
                .setNegativeButton("取消", null).setPositiveButton("开始查找", (d, w) -> requestWrite(payload)).show();
    }
    private void requestWrite(byte[] payload) {
        if (working || writing) return;
        pending = payload;
        if (checkSelfPermission(Manifest.permission.BLUETOOTH_SCAN) != PackageManager.PERMISSION_GRANTED ||
            checkSelfPermission(Manifest.permission.BLUETOOTH_CONNECT) != PackageManager.PERMISSION_GRANTED) {
            requestPermissions(new String[]{Manifest.permission.BLUETOOTH_SCAN, Manifest.permission.BLUETOOTH_CONNECT}, BLUETOOTH);
        } else connectBoard();
    }
    @Override public void onRequestPermissionsResult(int request, String[] permissions, int[] results) {
        super.onRequestPermissionsResult(request, permissions, results);
        if (request != BLUETOOTH) return;
        if (results.length == 2 && results[0] == PackageManager.PERMISSION_GRANTED && results[1] == PackageManager.PERMISSION_GRANTED && pending != null) {
            connectBoard();
        } else boardStatus.setText("需要允许「附近设备」权限才能连接板子，可在手机设置中开启后重试。");
    }
    private void connectBoard() {
        byte[] payload = pending; pending = null;
        try { writer.start(payload); }
        catch (SecurityException exception) {
            writer.close(); writing = false; setEditingEnabled(true);
            boardButton.setText("写入第 2 块板"); boardStatus.setText("请允许「附近设备」权限后重试。");
        }
    }
    @Override protected void onSaveInstanceState(Bundle state) {
        super.onSaveInstanceState(state);
        state.putString("name", name); state.putInt("tab", tab); state.putInt("selected", selected);
        state.putBoolean("editCameraStart", editCameraStart);
    }
    @Override protected void onStop() { dismissTouchRateHelp(); persistDraft(); super.onStop(); }
    @Override protected void onDestroy() {
        destroyed = true; dismissTouchRateHelp(); writer.close(); super.onDestroy();
    }
}
