package local.phonemirror.viewer;

import android.content.Context;
import android.graphics.*;
import android.view.MotionEvent;
import android.view.View;

final class LayoutCanvas extends View {
    static final int CAMERA_BOUNDS = 1;
    static final int CAMERA_START = 3;
    private final RectF area = new RectF();
    private final Paint p = new Paint(Paint.ANTI_ALIAS_FLAG | Paint.FILTER_BITMAP_FLAG);
    private final DashPathEffect joystickStartDashes = new DashPathEffect(new float[]{7, 4}, 0);
    private final java.util.function.IntConsumer changed;
    private Keymap map;
    private Bitmap picture;
    private int tool; // 0 joystick, 1 swipe bounds, 2 selected action, 3 swipe start
    private int selected = -1;
    private float x0, y0, x1, y1;
    private boolean tracking;
    private boolean placingAction;

    LayoutCanvas(Context context, java.util.function.IntConsumer changed) {
        super(context); this.changed = changed;
        setContentDescription("映射画布。点按放置摇杆或动作点，拖动设置视角边界或起点范围。");
    }
    void model(Keymap map, Bitmap bitmap) { this.map = map; picture = bitmap; tracking = false; invalidate(); }
    void tool(int tool, int selected, boolean placingAction) {
        this.tool = tool; this.selected = selected; this.placingAction = placingAction;
        tracking = false; invalidate();
    }
    private float px(double x) { return area.left + (float) x * area.width(); }
    private float py(double y) { return area.top + (float) y * area.height(); }
    @Override protected void onDraw(Canvas canvas) {
        super.onDraw(canvas);
        canvas.drawColor(0xff090f1b);
        if (map == null) return;
        float scale = Math.min((float) getWidth()/map.width, (float) getHeight()/map.height);
        float w = map.width * scale, h = map.height * scale;
        area.set((getWidth()-w)/2, (getHeight()-h)/2, (getWidth()+w)/2, (getHeight()+h)/2);
        p.setStyle(Paint.Style.FILL); p.setColor(0xff24324a);
        if (picture == null) canvas.drawRect(area, p); else canvas.drawBitmap(picture, null, area, p);
        canvas.save(); canvas.clipRect(area);
        if (map.cameraBoundsEnabled || tool == CAMERA_START) {
            p.setColor(map.cameraBoundsEnabled ? 0xff66d9ff : 0x9966d9ff);
            p.setStyle(Paint.Style.STROKE);
            p.setStrokeWidth(tool == CAMERA_BOUNDS ? 4 : 2);
            if (tracking && tool == CAMERA_BOUNDS) {
                canvas.drawRect(px(Math.min(x0,x1)), py(Math.min(y0,y1)), px(Math.max(x0,x1)), py(Math.max(y0,y1)), p);
            } else {
                canvas.drawRect(px(map.left), py(map.top), px(map.right), py(map.bottom), p);
            }
        }
        if (tool == CAMERA_BOUNDS || tool == CAMERA_START) drawCameraStart(canvas);
        drawJoystick(canvas, (float) map.radius * Math.min(w, h));
        p.setTextSize(13 * getResources().getDisplayMetrics().scaledDensity);
        for (int i = 0; i < map.actions.size(); i++) {
            Keymap.Action action = map.actions.get(i);
            if (!action.placed) continue;
            p.setColor(i == selected && tool == 2 ? 0xffffc959 : 0xffffe5b0);
            float range = (float) (map.actionRadiusPixels(action) * scale);
            p.setStyle(Paint.Style.STROKE);
            if (range > 0) canvas.drawCircle(px(action.x), py(action.y), range, p);
            p.setStyle(Paint.Style.FILL);
            canvas.drawCircle(px(action.x), py(action.y), i == selected && tool == 2 ? 10 : 6, p);
            p.setShadowLayer(4, 1, 2, Color.BLACK);
            p.setTextAlign(action.x > .7 ? Paint.Align.RIGHT : Paint.Align.LEFT);
            canvas.drawText(Keymap.keyLabel(action.key), px(action.x) + (action.x > .7 ? -12 : 12),
                    py(action.y) - 6, p);
            p.clearShadowLayer();
        }
        canvas.restore();
    }
    private void drawJoystick(Canvas canvas, float radius) {
        float centerX = px(map.x), centerY = py(map.y);
        float centerDot = 5;
        p.setStyle(Paint.Style.STROKE);
        long startPercent = Math.round(map.joystickStart);
        if (tool == 0 && startPercent > 0) {
            float startRadius = radius * startPercent / 100;
            p.setColor(0xffffc959);
            p.setStrokeWidth(2);
            p.setPathEffect(joystickStartDashes);
            canvas.drawCircle(centerX, centerY, startRadius, p);
            p.setPathEffect(null);
            centerDot = Math.min(centerDot, startRadius / 3);
        }
        p.setColor(0xff75f1aa);
        p.setStrokeWidth(tool == 0 ? 4 : 2);
        canvas.drawCircle(centerX, centerY, radius, p);
        p.setStyle(Paint.Style.FILL);
        canvas.drawCircle(centerX, centerY, centerDot, p);
    }
    private void drawCameraStart(Canvas canvas) {
        p.setColor(0xffffc959);
        p.setStrokeWidth(tool == CAMERA_START ? 4 : 2);
        double w = map.right - map.left, h = map.bottom - map.top;
        Keymap.CameraStart start = map.cameraStart;
        if (tool == CAMERA_START && tracking) {
            canvas.drawRect(px(Math.min(x0,x1)), py(Math.min(y0,y1)), px(Math.max(x0,x1)), py(Math.max(y0,y1)), p);
        } else if (start != null) {
            canvas.drawRect(px(map.left + w * start.left()), py(map.top + h * start.top()),
                    px(map.left + w * start.right()), py(map.top + h * start.bottom()), p);
        } else if (tool == CAMERA_START) {
            canvas.drawCircle(px(map.left + w / 2), py(map.top + h / 2), 5, p);
        }
    }
    private static float unit(float value) { return Math.max(0, Math.min(1, value)); }
    @Override public boolean onTouchEvent(MotionEvent event) {
        if (!isEnabled() || map == null || area.isEmpty()) return false;
        float x = unit((event.getX()-area.left)/area.width()), y = unit((event.getY()-area.top)/area.height());
        if (tool == CAMERA_START) {
            if (event.getActionMasked() == MotionEvent.ACTION_DOWN &&
                    (x < map.left || x > map.right || y < map.top || y > map.bottom)) return false;
            x = (float) Math.max(map.left, Math.min(map.right, x));
            y = (float) Math.max(map.top, Math.min(map.bottom, y));
        }
        switch (event.getActionMasked()) {
            case MotionEvent.ACTION_DOWN -> {
                if (!area.contains(event.getX(), event.getY()) || (tool == 2 && (!placingAction || selected < 0))) return false;
                getParent().requestDisallowInterceptTouchEvent(true);
                tracking = true; x0 = x1 = x; y0 = y1 = y;
                return true;
            }
            case MotionEvent.ACTION_MOVE -> {
                if (!tracking) return false;
                x1 = x; y1 = y; invalidate(); return true;
            }
            case MotionEvent.ACTION_UP -> {
                if (!tracking) return false;
                tracking = false; performClick();
                int newlyPlaced = -1;
                if (tool == 0) {
                    double r = map.radius * Math.min(map.width, map.height);
                    map.x = Math.max(r/map.width, Math.min(1-r/map.width, x));
                    map.y = Math.max(r/map.height, Math.min(1-r/map.height, y));
                } else if (tool == CAMERA_BOUNDS) {
                    if (Math.abs(x-x0) < .02 || Math.abs(y-y0) < .02) { invalidate(); return true; }
                    map.left = Math.min(x,x0); map.right = Math.max(x,x0); map.top = Math.min(y,y0); map.bottom = Math.max(y,y0);
                } else if (tool == CAMERA_START) {
                    double w = map.right - map.left, h = map.bottom - map.top;
                    if (Math.abs(x-x0) / w < Keymap.MIN_START_SPAN || Math.abs(y-y0) / h < Keymap.MIN_START_SPAN) {
                        invalidate();
                        return true;
                    }
                    map.cameraStart = new Keymap.CameraStart(
                            unit((float) ((Math.min(x,x0) - map.left) / w)),
                            unit((float) ((Math.min(y,y0) - map.top) / h)),
                            unit((float) ((Math.max(x,x0) - map.left) / w)),
                            unit((float) ((Math.max(y,y0) - map.top) / h)));
                } else {
                    Keymap.Action action = map.actions.get(selected);
                    if (!action.placed) newlyPlaced = selected;
                    action.x = x; action.y = y; action.placed = true;
                }
                changed.accept(newlyPlaced); invalidate(); return true;
            }
            case MotionEvent.ACTION_CANCEL -> { tracking = false; invalidate(); return true; }
        }
        return true;
    }
    @Override public boolean performClick() { return super.performClick(); }
}
