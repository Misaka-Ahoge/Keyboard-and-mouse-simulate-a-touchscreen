package local.phonemirror.viewer;

import org.json.JSONArray;
import org.json.JSONException;
import org.json.JSONObject;
import java.nio.ByteBuffer;
import java.nio.ByteOrder;
import java.util.ArrayList;
import java.util.HashSet;
import java.util.LinkedHashMap;
import java.util.Map;

final class Keymap {
    static final Map<String, Integer> KEYS = new LinkedHashMap<>();
    static final int MAX_ACTIONS;
    private static final int BOARD_PROFILE_BYTES = 768;
    static final double MIN_START_SPAN = .005;
    static {
        for (int i = 0; i < 26; ++i) KEYS.put(String.valueOf((char) ('A' + i)), 4 + i);
        for (int i = 0; i < 10; ++i) KEYS.put(String.valueOf("1234567890".charAt(i)), 30 + i);
        String[] names = {"Enter", "Esc", "Tab", "Space", "·", "Caps Lock", "Right", "Left", "Down", "Up", "Ctrl", "Shift", "Alt"};
        int[] codes = {40, 41, 43, 44, 53, 57, 79, 80, 81, 82, 160, 161, 162};
        for (int i = 0; i < names.length; ++i) KEYS.put(names[i], codes[i]);
        for (int i = 1; i <= 12; ++i) KEYS.put("F" + i, 57 + i);
        KEYS.put("Home", 0x4A); KEYS.put("End", 0x4D);
        KEYS.put("MouseLeft", 176); KEYS.put("MouseRight", 177); KEYS.put("MouseMiddle", 178);
        KEYS.put("MouseX1", 179); KEYS.put("MouseX2", 180);
        KEYS.put("MouseWheelUp", 181); KEYS.put("MouseWheelDown", 182);
        MAX_ACTIONS = 51;
    }
    static String keyLabel(String key) {
        return switch (key) {
            case "MouseLeft" -> "鼠标左键";
            case "MouseRight" -> "鼠标右键";
            case "MouseMiddle" -> "鼠标中键";
            case "MouseX1" -> "鼠标侧键 1";
            case "MouseX2" -> "鼠标侧键 2";
            case "MouseWheelUp" -> "滚轮上滑";
            case "MouseWheelDown" -> "滚轮下滑";
            case "Space" -> "空格";
            case "Caps Lock" -> "CapsLk";
            case "Up" -> "↑";
            case "Down" -> "↓";
            case "Left" -> "←";
            case "Right" -> "→";
            default -> key;
        };
    }
    static final class Action {
        String key;
        double x, y;
        double radiusMm;
        boolean placed;
        int ruleType;
        double gapLow = 100, gapHigh = 100;
        final ArrayList<Integer> steps = new ArrayList<>();
        Action(String key) { this.key = key; radiusMm = 3.0; }
        Action(String key, double x, double y, double radiusMm) {
            this.key = key; this.x = x; this.y = y; this.radiusMm = radiusMm; placed = true;
        }
    }
    int width, height, rotation = -1;
    final String[] directions = {"W", "A", "S", "D"};
    double x = .23, y = .73, radius = .115, left = .5, top = .17, right = .94, bottom = .57;
    // Coordinates relative to the swipe area, so the inner box follows it.
    record CameraStart(double left, double top, double right, double bottom) { }
    CameraStart cameraStart;
    double gainX = 1.3, gainY = 1.3;
    double joystickStart = 0, joystickEnd = 0, cameraIdleLow = 80, cameraIdleHigh = 80;
    int touchRateHz = 1000;
    double joystickIntervalLow = 20, joystickIntervalHigh = 50;
    double joystickHoldIntervalLow = 20, joystickHoldIntervalHigh = 50;
    double turnDurationLow = 50, turnDurationHigh = 90;
    int joystickAngle = 12, joystickAmplitude = 5;
    int joystickHoldAngle, joystickHoldAmplitude;
    boolean cameraBoundsEnabled = true;
    String cursorToggle = "End";
    String sprintKey = "Shift";
    double sprintExtra = .5;
    double displayDpi = 400.0;
    final ArrayList<Action> actions = new ArrayList<>();
    record TapGap(int low, int high) {
        boolean valid() { return low >= 10 && high >= low && high <= 5000; }
    }
    static final TapGap DEFAULT_TAP_GAP = new TapGap(10, 10);
    private final LinkedHashMap<String, TapGap> tapGaps = new LinkedHashMap<>();

    boolean multiplePoints(String key) {
        int count = 0;
        for (Action a : actions) if (a.placed && a.key.equals(key) && ++count == 2) return true;
        return false;
    }
    TapGap tapGap(String key) { return tapGaps.getOrDefault(key, DEFAULT_TAP_GAP); }
    void setTapGap(String key, TapGap gap) {
        if (!gap.valid()) throw new IllegalArgumentException("无效的同键触点间隔");
        if (gap.equals(DEFAULT_TAP_GAP)) tapGaps.remove(key);
        else tapGaps.put(key, gap);
    }
    void removeUnusedTapGaps() {
        tapGaps.keySet().removeIf(key -> actions.stream().noneMatch(a -> a.key.equals(key)));
    }
    String screenshot;

    Keymap(int width, int height) { this.width = width; this.height = height; }
    double actionRadiusPixels(Action action) { return action.radiusMm == 0 ? 0 : action.radiusMm / 25.4 * displayDpi; }

    String touchRemovalBlock(Action action) {
        if (action.ruleType == 16)
            return "请先在「动作功能」中将「鼠标控制触点」改为「普通触控」，再移除触点。";
        int index = actions.indexOf(action);
        if (action.ruleType == 4 || actions.stream().anyMatch(
                other -> other.ruleType == 8 && other.steps.contains(index)))
            return "这个触点正用于连点或宏，请先修改对应的动作功能。";
        return null;
    }

    int orderNewPlacement(int index) {
        int lastSibling = index;
        String key = actions.get(index).key;
        for (int i = index + 1; i < actions.size(); ++i)
            if (actions.get(i).placed && actions.get(i).key.equals(key)) lastSibling = i;
        if (lastSibling == index) return index;
        actions.add(lastSibling, actions.remove(index));
        int destination = lastSibling;
        for (Action action : actions)
            action.steps.replaceAll(step -> step == index ? destination :
                    step > index && step <= destination ? step - 1 : step);
        return destination;
    }

    Keymap copy() {
        Keymap clone = new Keymap(width, height);
        clone.rotation = rotation; clone.screenshot = screenshot;
        System.arraycopy(directions, 0, clone.directions, 0, directions.length);
        clone.x = x; clone.y = y; clone.radius = radius;
        clone.left = left; clone.top = top; clone.right = right; clone.bottom = bottom;
        clone.cameraStart = cameraStart;
        clone.gainX = gainX; clone.gainY = gainY; clone.displayDpi = displayDpi;
        clone.touchRateHz = touchRateHz;
        clone.tapGaps.putAll(tapGaps);
        clone.joystickStart = joystickStart; clone.joystickEnd = joystickEnd;
        clone.cameraIdleLow = cameraIdleLow; clone.cameraIdleHigh = cameraIdleHigh;
        clone.joystickIntervalLow = joystickIntervalLow; clone.joystickIntervalHigh = joystickIntervalHigh;
        clone.joystickHoldIntervalLow = joystickHoldIntervalLow;
        clone.joystickHoldIntervalHigh = joystickHoldIntervalHigh;
        clone.joystickHoldAngle = joystickHoldAngle; clone.joystickHoldAmplitude = joystickHoldAmplitude;
        clone.turnDurationLow = turnDurationLow; clone.turnDurationHigh = turnDurationHigh;
        clone.joystickAngle = joystickAngle; clone.joystickAmplitude = joystickAmplitude; clone.cursorToggle = cursorToggle;
        clone.cameraBoundsEnabled = cameraBoundsEnabled;
        clone.sprintKey = sprintKey; clone.sprintExtra = sprintExtra;
        for (Action action : actions) clone.actions.add(new Action(action.key, action.x, action.y, action.radiusMm));
        for (int i = 0; i < actions.size(); i++) {
            Action source = actions.get(i), target = clone.actions.get(i);
            target.placed = source.placed;
            target.ruleType = source.ruleType; target.gapLow = source.gapLow; target.gapHigh = source.gapHigh;
            target.steps.addAll(source.steps);
        }
        return clone;
    }

    static Keymap parse(String text) throws JSONException {
        JSONObject root = new JSONObject(text.startsWith("\ufeff") ? text.substring(1) : text);
        int version = integer(root.get("version"));
        if (version < 1 || version > 7) throw new JSONException("不支持这个配置版本。");
        JSONArray size = vector(root.getJSONArray("size"), 2);
        Keymap map = new Keymap(integer(size.get(0)), integer(size.get(1)));
        if (root.has("display_dpi")) map.displayDpi = number(root.get("display_dpi"));
        if (!root.isNull("rotation")) {
            map.rotation = integer(root.get("rotation"));
            if (map.rotation < 0 || map.rotation > 3) throw new JSONException("触控方向无效。");
        }
        JSONObject joy = root.getJSONObject("joystick"), camera = root.getJSONObject("camera");
        JSONArray center = vector(joy.getJSONArray("center"), 2), keys = vector(joy.getJSONArray("keys"), 4);
        for (int i = 0; i < 4; ++i) map.directions[i] = key(keys.get(i));
        map.x = number(center.get(0)); map.y = number(center.get(1)); map.radius = number(joy.get("radius"));
        if (joy.has("sprint_key")) map.sprintKey = key(joy.get("sprint_key"));
        if (joy.has("sprint_extra")) map.sprintExtra = number(joy.get("sprint_extra"));
        JSONArray box = vector(camera.getJSONArray("bounds"), 4);
        map.left = number(box.get(0)); map.top = number(box.get(1));
        map.right = number(box.get(2)); map.bottom = number(box.get(3));
        if (camera.has("start_range")) {
            JSONArray start = vector(camera.getJSONArray("start_range"), 4);
            map.cameraStart = new CameraStart(number(start.get(0)), number(start.get(1)),
                    number(start.get(2)), number(start.get(3)));
        }
        boolean dual = version == 3 || version == 5 || version == 7;
        map.gainX = number(camera.get(dual ? "sensitivity_x" : "sensitivity"));
        map.gainY = dual ? number(camera.get("sensitivity_y")) : map.gainX;
        if (root.has("options")) {
            JSONObject options = root.getJSONObject("options");
            map.joystickStart = number(options.opt("joystick_start"));
            if (options.has("joystick_end")) map.joystickEnd = number(options.get("joystick_end"));
            map.joystickIntervalLow = number(options.opt("joystick_interval_low"));
            map.joystickIntervalHigh = number(options.opt("joystick_interval_high"));
            map.turnDurationLow = number(options.opt("turn_duration_low"));
            map.turnDurationHigh = number(options.opt("turn_duration_high"));
            map.cameraIdleLow = number(options.opt("camera_idle_low"));
            map.cameraIdleHigh = number(options.opt("camera_idle_high"));
            map.joystickAngle = integer(options.opt("joystick_angle"));
            map.joystickAmplitude = integer(options.opt("joystick_amplitude"));
            if (options.has("joystick_hold_angle")) map.joystickHoldAngle = integer(options.get("joystick_hold_angle"));
            if (options.has("joystick_hold_amplitude")) map.joystickHoldAmplitude = integer(options.get("joystick_hold_amplitude"));
            if (options.has("joystick_hold_interval_low")) map.joystickHoldIntervalLow = number(options.get("joystick_hold_interval_low"));
            if (options.has("joystick_hold_interval_high")) map.joystickHoldIntervalHigh = number(options.get("joystick_hold_interval_high"));
            map.cursorToggle = key(options.opt("cursor_toggle"));
            map.cameraBoundsEnabled = options.optBoolean("camera_bounds", true);
            if (options.has("touch_rate_hz")) map.touchRateHz = integer(options.get("touch_rate_hz"));
        }
        JSONArray actions = root.getJSONArray("actions");
        if (actions.length() > MAX_ACTIONS) throw new JSONException("动作点过多。");
        for (int i = 0; i < actions.length(); ++i) {
            JSONObject item = actions.getJSONObject(i);
            Object value = item.get("key");
            if (version == 1 && value instanceof String old) value = switch (old) {
                case "L" -> "MouseLeft"; case "R" -> "MouseRight";
                case "X1" -> "MouseX1"; case "X2" -> "MouseX2"; default -> old;
            };
            Action action = new Action(key(value));
            if (!item.isNull("point")) {
                JSONArray point = vector(item.getJSONArray("point"), 2);
                action.x = number(point.get(0)); action.y = number(point.get(1)); action.placed = true;
                action.radiusMm = 0;
            }
            if (item.has("radius_mm")) action.radiusMm = number(item.get("radius_mm"));
            if (item.opt("automation") instanceof JSONObject rule) {
                action.ruleType = rule.optInt("type", 0);
                action.gapLow = rule.has("gap_low") ? number(rule.get("gap_low")) : 100;
                action.gapHigh = rule.has("gap_high") ? number(rule.get("gap_high")) : action.gapLow;
                JSONArray steps = rule.optJSONArray("steps");
                if (steps != null) for (int j = 0; j < steps.length(); j++) action.steps.add(integer(steps.get(j)));
            }
            map.actions.add(action);
        }
        if (version >= 6) {
            JSONArray gaps = root.getJSONArray("tap_intervals_ms");
            var seen = new HashSet<String>();
            for (int i = 0; i < gaps.length(); ++i) {
                JSONArray entry = vector(gaps.getJSONArray(i), 3);
                String k = key(entry.get(0));
                TapGap gap = new TapGap(integer(entry.get(1)), integer(entry.get(2)));
                if (!gap.valid() || !seen.add(k) || map.actions.stream().noneMatch(a -> a.key.equals(k)))
                    throw new JSONException("「" + keyLabel(k) + "」的同键触点间隔无效。");
                map.setTapGap(k, gap);
            }
        }
        if (root.opt("screenshot_png") instanceof String encoded) map.screenshot = encoded;
        map.validate(false);
        return map;
    }

    private static JSONArray vector(JSONArray values, int count) throws JSONException {
        if (values.length() != count) throw new JSONException("配置字段数量不正确。");
        return values;
    }
    private static double number(Object value) throws JSONException {
        if (value instanceof Number n && Double.isFinite(n.doubleValue())) return n.doubleValue();
        throw new JSONException("配置含有无效数值。");
    }
    private static int integer(Object value) throws JSONException {
        double n = number(value);
        if (n != (int) n) throw new JSONException("配置含有无效整数。");
        return (int) n;
    }
    private static String key(Object value) throws JSONException {
        if (value instanceof String s && KEYS.containsKey(s)) return s;
        throw new JSONException("配置含有不支持的按键。");
    }
    private static boolean range(double value, double min, double max) { return value >= min && value <= max; }

    void validate(boolean writing) throws JSONException {
        if (width < 1 || height < 1 || width > 65535 || height > 65535 || rotation < -1 || rotation > 3)
            throw new JSONException("截图尺寸或触控方向无效。");
        if (!range(displayDpi, 72, 1000)) throw new JSONException("屏幕 DPI 信息无效。");
        if (writing && rotation < 0) throw new JSONException("请先设置触控方向。");
        double r = radius * Math.min(width, height);
        if (!range(radius, .005, .45) || Math.min(x, 1-x)*width + 1e-9 < r || Math.min(y, 1-y)*height + 1e-9 < r)
            throw new JSONException("摇杆超出画面，请调整中心或半径。");
        if (!range(left, 0, 1) || !range(top, 0, 1) || !range(right, 0, 1) || !range(bottom, 0, 1)
                || right-left < .02 || bottom-top < .02) throw new JSONException("请框选一个有效的视角区域。");
        CameraStart start = cameraStart;
        if (writing && start == null) throw new JSONException("请先设置视角起点范围。");
        if (start != null && (!range(start.left(), 0, 1) || !range(start.right(), 0, 1)
                || !range(start.top(), 0, 1) || !range(start.bottom(), 0, 1)
                || start.right() - start.left() < MIN_START_SPAN || start.bottom() - start.top() < MIN_START_SPAN))
            throw new JSONException("请在视角区域内重新框选起点范围。");
        if (!range(gainX, .1, 8) || !range(gainY, .1, 8)) throw new JSONException("两轴灵敏度须在 0.1–8 之间。");
        if (touchRateHz != 125 && touchRateHz != 250 && touchRateHz != 500 && touchRateHz != 1000)
            throw new JSONException("触点移动上报频率无效。");
        if (!range(joystickStart, 0, 90) || !range(joystickEnd, 0, 90) || !range(joystickIntervalLow, 10, 500) ||
                !range(joystickIntervalHigh, joystickIntervalLow, 500) ||
                !range(joystickHoldIntervalLow, 10, 500) ||
                !range(joystickHoldIntervalHigh, joystickHoldIntervalLow, 500) ||
                !range(turnDurationLow, 0, 500) || !range(turnDurationHigh, turnDurationLow, 500) ||
                !range(cameraIdleLow, 16, 2000) || !range(cameraIdleHigh, cameraIdleLow, 2000) ||
                joystickAngle < 0 || joystickAngle > 30 || joystickAmplitude < 0 || joystickAmplitude > 30 ||
                joystickHoldAngle < 0 || joystickHoldAngle > 30 || joystickHoldAmplitude < 0 || joystickHoldAmplitude > 30 ||
                !KEYS.containsKey(cursorToggle) || KEYS.get(cursorToggle) >= 0xA0)
            throw new JSONException("摇杆、视角或光标参数无效。");
        if (!range(sprintExtra, 0, 1) || !KEYS.containsKey(sprintKey) || KEYS.get(sprintKey) >= 176)
            throw new JSONException("奔跑键必须是键盘按键，额外距离须在 0%–100% 之间。");
        HashSet<String> used = new HashSet<>();
        for (String direction : directions) {
            if (key(direction).startsWith("Mouse")) throw new JSONException("摇杆方向只能绑定键盘。");
            if (!used.add(direction)) throw new JSONException("同一个按键只能绑定一次。");
        }
        if (used.contains(cursorToggle) || sprintKey.equals(cursorToggle))
            throw new JSONException("光标启停键不能与摇杆方向或奔跑键重复。");
        if (actions.size() > MAX_ACTIONS) throw new JSONException("动作点过多。");
        var addedKeys = new HashSet<String>();
        var repeatedKeys = new HashSet<String>();
        for (Action action : actions)
            if (!addedKeys.add(action.key)) repeatedKeys.add(action.key);
        for (Action action : actions) {
            if (used.contains(key(action.key))) throw new JSONException("动作按键不能占用摇杆方向键。");
            if (cursorToggle.equals(action.key)) throw new JSONException("光标启停键不能与动作按键重复。");
            if (action.placed && (!range(action.x, 0, 1) || !range(action.y, 0, 1)))
                throw new JSONException("动作点超出画面。");
            if (!(action.radiusMm == 0 || range(action.radiusMm, .5, 10)))
                throw new JSONException("按键点击范围须为 0（单点）或 0.5–10 毫米。");
            if (action.ruleType >= 4 && repeatedKeys.contains(action.key))
                throw new JSONException("「" + keyLabel(action.key) + "」绑定了多个动作，不能设置连点、宏或鼠标控制触点。");
            if ((action.ruleType == 4 || action.ruleType == 16) && !action.placed)
                throw new JSONException("「" + keyLabel(action.key) + "」的" +
                        (action.ruleType == 16 ? "鼠标控制触点" : "连点") + "需要先放置触点。");
            if ((action.ruleType < 0 || (action.ruleType > 3 && action.ruleType != 4 && action.ruleType != 8 && action.ruleType != 16)) ||
                    (action.ruleType >= 4 && (!range(action.gapLow, 10, 5000) || !range(action.gapHigh, action.gapLow, 5000))) ||
                    action.ruleType == 8 && (action.steps.isEmpty() || action.steps.size() > 12))
                throw new JSONException("连点、宏或鼠标控制触点参数无效。");
            if (action.ruleType == 8) for (int step : action.steps)
                if (step < 0 || step >= actions.size() || !actions.get(step).placed)
                    throw new JSONException("宏的每一步都需要选择已放置的触点。");
        }
    }

    JSONObject json() throws JSONException {
        JSONArray items = new JSONArray();
        for (Action a : actions) {
            JSONObject item = new JSONObject().put("key", a.key).put("point", a.placed ? array(a.x, a.y) : JSONObject.NULL)
                    .put("radius_mm", a.radiusMm);
            if (a.ruleType != 0) {
                JSONArray steps = new JSONArray();
                for (int step : a.steps) steps.put(step);
                item.put("automation", new JSONObject().put("type", a.ruleType)
                        .put("gap_low", a.gapLow).put("gap_high", a.gapHigh).put("steps", steps));
            }
            items.put(item);
        }
        JSONObject camera = new JSONObject().put("bounds", array(left, top, right, bottom));
        if (cameraStart != null) camera.put("start_range",
                array(cameraStart.left(), cameraStart.top(), cameraStart.right(), cameraStart.bottom()));
        boolean dual = gainX != gainY;
        boolean extraOptions = touchRateHz != 1000 || joystickEnd != 0;
        int version = (!tapGaps.isEmpty() ? 6 : extraOptions ? 4 : 2) + (dual ? 1 : 0);
        if (dual) camera.put("sensitivity_x", gainX).put("sensitivity_y", gainY);
        else camera.put("sensitivity", gainX);
        JSONObject options = new JSONObject().put("joystick_start", joystickStart).put("joystick_end", joystickEnd)
                .put("joystick_interval_low", joystickIntervalLow).put("joystick_interval_high", joystickIntervalHigh)
                .put("turn_duration_low", turnDurationLow).put("turn_duration_high", turnDurationHigh)
                .put("camera_idle_low", cameraIdleLow).put("camera_idle_high", cameraIdleHigh)
                .put("joystick_angle", joystickAngle).put("joystick_amplitude", joystickAmplitude)
                .put("joystick_hold_angle", joystickHoldAngle).put("joystick_hold_amplitude", joystickHoldAmplitude)
                .put("joystick_hold_interval_low", joystickHoldIntervalLow).put("joystick_hold_interval_high", joystickHoldIntervalHigh)
                .put("touch_rate_hz", touchRateHz)
                .put("cursor_toggle", cursorToggle).put("camera_bounds", cameraBoundsEnabled);
        JSONObject root = new JSONObject().put("version", version)
                .put("size", array(width, height)).put("rotation", rotation < 0 ? JSONObject.NULL : rotation)
                .put("display_dpi", displayDpi)
                .put("joystick", new JSONObject().put("keys", array((Object[]) directions))
                        .put("center", array(x, y)).put("radius", radius)
                        .put("sprint_key", sprintKey).put("sprint_extra", sprintExtra))
                .put("options", options)
                .put("camera", camera).put("actions", items);
        if (!tapGaps.isEmpty()) {
            JSONArray gaps = new JSONArray();
            tapGaps.forEach((key, gap) -> gaps.put(array(key, gap.low(), gap.high())));
            root.put("tap_intervals_ms", gaps);
        }
        if (screenshot != null) root.put("screenshot_png", screenshot);
        return root;
    }
    private static JSONArray array(Object... items) {
        JSONArray arr = new JSONArray();
        for (Object item : items) arr.put(item);
        return arr;
    }
    private static short axis(double number) { return (short) Math.rint(number * 32767); }
    private int touchIntervalMs() {
        return switch (touchRateHz) {
            case 1000 -> 1;
            case 500 -> 2;
            case 250 -> 4;
            default -> 8;
        };
    }
    byte[] wire() throws JSONException {
        validate(true);
        boolean dual = gainX != gainY;
        var gaps = new LinkedHashMap<>(tapGaps);
        gaps.keySet().removeIf(key -> !multiplePoints(key));
        boolean hasExtraOptions = !gaps.isEmpty() || touchRateHz != 1000 || joystickEnd != 0;
        CameraStart start = cameraStart;
        int wireVersion = (!gaps.isEmpty() ? 19 : hasExtraOptions ? 17 : 15) + (dual ? 1 : 0);
        int rangeBytes = start == null ? 0 : 8;
        int header = (dual ? 29 : 27) + 3 + rangeBytes;
        int length = header + 7 * actions.size() + 24 + (hasExtraOptions ? 2 : 0);
        if (!gaps.isEmpty()) length += 1 + 5 * gaps.size();
        int ruleCount = 0;
        for (Action action : actions) {
            if (action.ruleType == 0) continue;
            ++ruleCount;
            length += action.ruleType < 4 ? 2 : 7 + (action.ruleType == 8 ? action.steps.size() : 0);
        }
        if (length > BOARD_PROFILE_BYTES)
            throw new JSONException("动作点太多，无法写入板 2。请减少动作点后重试。");
        ByteBuffer b = ByteBuffer.allocate(length).order(ByteOrder.LITTLE_ENDIAN);
        b.put((byte) wireVersion).put((byte) Math.max(0, rotation)).putShort((short) width).putShort((short) height);
        for (String key : directions) b.put(KEYS.get(key).byteValue());
        for (double value : new double[]{x, y, radius, left, top, right, bottom}) b.putShort(axis(value));
        b.putShort((short) Math.rint(1000 * gainX));
        if (dual) b.putShort((short) Math.rint(1000 * gainY));
        b.put(KEYS.get(sprintKey).byteValue()).putShort(axis(sprintExtra));
        if (start != null)
            b.putShort(axis(start.left())).putShort(axis(start.top()))
                    .putShort(axis(start.right())).putShort(axis(start.bottom()));
        b.put((byte) actions.size());
        for (Action a : actions) {
            b.put(KEYS.get(a.key).byteValue());
            if (!a.placed) {
                b.putShort((short) -1).putShort((short) -1).putShort((short) 0);
                continue;
            }
            b.putShort(axis(a.x)).putShort(axis(a.y));
            double fraction = a.radiusMm / 25.4 * displayDpi / Math.min(width, height);
            b.putShort(axis(Math.min(1, fraction)));
        }
        b.put((byte) Math.round(joystickStart));
        b.put((byte) joystickAngle).put((byte) joystickAmplitude).put((byte) KEYS.get(cursorToggle).intValue())
                .put((byte) (cameraBoundsEnabled ? 1 : 0));
        b.putShort((short) Math.round(joystickIntervalLow)).putShort((short) Math.round(joystickIntervalHigh));
        b.putShort((short) Math.round(turnDurationLow)).putShort((short) Math.round(turnDurationHigh));
        b.putShort((short) Math.round(cameraIdleLow)).putShort((short) Math.round(cameraIdleHigh));
        b.put((byte) joystickHoldAngle).put((byte) joystickHoldAmplitude);
        b.putShort((short) Math.round(joystickHoldIntervalLow)).putShort((short) Math.round(joystickHoldIntervalHigh));
        if (hasExtraOptions) {
            b.put((byte) touchIntervalMs());
            b.put((byte) Math.round(joystickEnd));
        }
        b.put((byte) ruleCount);
        for (int i = 0; i < actions.size(); i++) {
            Action a = actions.get(i);
            if (a.ruleType == 0) continue;
            b.put((byte) i).put((byte) a.ruleType);
            if (a.ruleType >= 4) {
                b.putShort((short) Math.round(a.gapLow)).putShort((short) Math.round(a.gapHigh))
                        .put((byte) (a.ruleType == 8 ? a.steps.size() : 0));
                if (a.ruleType == 8) for (int step : a.steps) b.put((byte) step);
            }
        }
        if (!gaps.isEmpty()) {
            b.put((byte) gaps.size());
            gaps.forEach((key, gap) -> b.put(KEYS.get(key).byteValue())
                    .putShort((short) gap.low()).putShort((short) gap.high()));
        }
        return b.array();
    }
}
