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
    private boolean movingJoystick;
    private double dragStartX, dragStartY;
    private float zoom = 1f, panX = 0f, panY = 0f;
    private boolean pinching;
    private float pinchStartZoom = 1f, pinchStartDistance = 1f, pinchBaseX, pinchBaseY;

    LayoutCanvas(Context context, java.util.function.IntConsumer changed) {
        super(context); this.changed = changed;
        setContentDescription("映射画布。打开移动开关后拖动调整摇杆或触点，视角页拖动边界或起点范围，双指放大缩小并平移。");
    }
    void model(Keymap map, Bitmap bitmap) {
        cancelTracking();
        if (this.map != map || picture != bitmap) resetZoom();
        this.map = map; picture = bitmap; tracking = false; pinching = false; invalidate();
    }
    private void resetZoom() { zoom = 1f; panX = panY = 0f; pinching = false; }
    void tool(int tool, int selected, boolean placingAction, boolean movingJoystick) {
        cancelTracking();
        this.tool = tool; this.selected = selected; this.placingAction = placingAction;
        this.movingJoystick = movingJoystick;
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
        clampView();
        canvas.save();
        canvas.translate(panX, panY);
        canvas.scale(zoom, zoom);
        p.setStyle(Paint.Style.FILL); p.setColor(0xff24324a);
        if (picture == null) canvas.drawRect(area, p); else canvas.drawBitmap(picture, null, area, p);
        canvas.save(); canvas.clipRect(area);
        if (map.cameraBoundsEnabled || tool == CAMERA_START) {
            p.setColor(map.cameraBoundsEnabled ? 0xff66d9ff : 0x9966d9ff);
            p.setStyle(Paint.Style.STROKE);
            p.setStrokeWidth((tool == CAMERA_BOUNDS ? 4 : 2) / zoom);
            if (tracking && tool == CAMERA_BOUNDS) {
                canvas.drawRect(px(Math.min(x0,x1)), py(Math.min(y0,y1)), px(Math.max(x0,x1)), py(Math.max(y0,y1)), p);
            } else {
                canvas.drawRect(px(map.left), py(map.top), px(map.right), py(map.bottom), p);
            }
        }
        if (tool == CAMERA_BOUNDS || tool == CAMERA_START) drawCameraStart(canvas);
        drawJoystick(canvas, (float) map.radius * Math.min(w, h));
        p.setTextSize(13 * getResources().getDisplayMetrics().scaledDensity / zoom);
        for (int i = 0; i < map.actions.size(); i++) {
            Keymap.Action action = map.actions.get(i);
            if (!action.placed) continue;
            p.setColor(i == selected && tool == 2 ? 0xffffc959 : 0xffffe5b0);
            float range = (float) (map.actionRadiusPixels(action) * scale);
            p.setStyle(Paint.Style.STROKE);
            p.setStrokeWidth((i == selected && tool == 2 ? 4 : 2) / zoom);
            if (range > 0) canvas.drawCircle(px(action.x), py(action.y), range, p);
            p.setStyle(Paint.Style.FILL);
            canvas.drawCircle(px(action.x), py(action.y), (i == selected && tool == 2 ? 10 : 6) / zoom, p);
            p.setShadowLayer(4 / zoom, 1 / zoom, 2 / zoom, Color.BLACK);
            p.setTextAlign(action.x > .7 ? Paint.Align.RIGHT : Paint.Align.LEFT);
            canvas.drawText(Keymap.keyLabel(action.key), px(action.x) + (action.x > .7 ? -12 : 12) / zoom,
                    py(action.y) - 6 / zoom, p);
            p.clearShadowLayer();
        }
        canvas.restore();
        canvas.restore();
    }
    private void drawJoystick(Canvas canvas, float radius) {
        float centerX = px(map.x), centerY = py(map.y);
        float centerDot = 5 / zoom;
        p.setStyle(Paint.Style.STROKE);
        long startPercent = Math.round(map.joystickStart);
        if (tool == 0 && startPercent > 0) {
            float startRadius = radius * startPercent / 100;
            p.setColor(0xffffc959);
            p.setStrokeWidth(2 / zoom);
            p.setPathEffect(joystickStartDashes);
            canvas.drawCircle(centerX, centerY, startRadius, p);
            p.setPathEffect(null);
            centerDot = Math.min(centerDot, startRadius / 3);
        }
        p.setColor(0xff75f1aa);
        p.setStrokeWidth((tool == 0 ? 4 : 2) / zoom);
        canvas.drawCircle(centerX, centerY, radius, p);
        p.setStyle(Paint.Style.FILL);
        canvas.drawCircle(centerX, centerY, centerDot, p);
    }
    private void drawCameraStart(Canvas canvas) {
        p.setColor(0xffffc959);
        p.setStrokeWidth((tool == CAMERA_START ? 4 : 2) / zoom);
        double w = map.right - map.left, h = map.bottom - map.top;
        Keymap.CameraStart start = map.cameraStart;
        if (tool == CAMERA_START && tracking) {
            canvas.drawRect(px(Math.min(x0,x1)), py(Math.min(y0,y1)), px(Math.max(x0,x1)), py(Math.max(y0,y1)), p);
        } else if (start != null) {
            canvas.drawRect(px(map.left + w * start.left()), py(map.top + h * start.top()),
                    px(map.left + w * start.right()), py(map.top + h * start.bottom()), p);
        } else if (tool == CAMERA_START) {
            canvas.drawCircle(px(map.left + w / 2), py(map.top + h / 2), 5 / zoom, p);
        }
    }
    private static float unit(float value) { return Math.max(0, Math.min(1, value)); }
    private void setJoystickCenter(float x, float y) {
        double r = map.radius * Math.min(map.width, map.height);
        map.x = Math.max(r/map.width, Math.min(1-r/map.width, x));
        map.y = Math.max(r/map.height, Math.min(1-r/map.height, y));
    }
    private void cancelTracking() {
        if (tracking && map != null) {
            if (tool == 0) {
                map.x = dragStartX; map.y = dragStartY;
            } else if (tool == 2 && selected >= 0 && selected < map.actions.size()) {
                Keymap.Action action = map.actions.get(selected);
                action.x = dragStartX; action.y = dragStartY;
            }
        }
        tracking = false;
    }
    private void clampView() {
        if (getWidth() <= 0 || getHeight() <= 0 || area.isEmpty()) return;
        zoom = Math.max(1f, Math.min(6f, zoom));
        float scaledWidth = zoom * area.width(), scaledHeight = zoom * area.height();
        if (scaledWidth <= getWidth()) panX = (getWidth() - scaledWidth) / 2f - zoom * area.left;
        else panX = Math.max(getWidth() - zoom * area.right, Math.min(-zoom * area.left, panX));
        if (scaledHeight <= getHeight()) panY = (getHeight() - scaledHeight) / 2f - zoom * area.top;
        else panY = Math.max(getHeight() - zoom * area.bottom, Math.min(-zoom * area.top, panY));
    }
    private void beginPinch(MotionEvent event) {
        cancelTracking();
        pinching = true;
        pinchStartZoom = zoom;
        float dx = event.getX(1) - event.getX(0), dy = event.getY(1) - event.getY(0);
        pinchStartDistance = Math.max(1f, (float) Math.hypot(dx, dy));
        float midX = (event.getX(0) + event.getX(1)) / 2f;
        float midY = (event.getY(0) + event.getY(1)) / 2f;
        pinchBaseX = (midX - panX) / zoom;
        pinchBaseY = (midY - panY) / zoom;
        invalidate();
    }
    private void updatePinch(MotionEvent event) {
        float dx = event.getX(1) - event.getX(0), dy = event.getY(1) - event.getY(0);
        float distance = Math.max(1f, (float) Math.hypot(dx, dy));
        float nextZoom = Math.max(1f, Math.min(6f, pinchStartZoom * distance / pinchStartDistance));
        float midX = (event.getX(0) + event.getX(1)) / 2f;
        float midY = (event.getY(0) + event.getY(1)) / 2f;
        zoom = nextZoom;
        panX = midX - zoom * pinchBaseX;
        panY = midY - zoom * pinchBaseY;
        clampView();
        invalidate();
    }
    @Override public boolean onTouchEvent(MotionEvent event) {
        if (!isEnabled() || map == null || area.isEmpty()) return false;
        final int eventAction = event.getActionMasked();
        if (eventAction == MotionEvent.ACTION_POINTER_DOWN && event.getPointerCount() >= 2) {
            if (!pinching) beginPinch(event);
            return true;
        }
        if (pinching) {
            if (eventAction == MotionEvent.ACTION_MOVE && event.getPointerCount() >= 2) updatePinch(event);
            else if (eventAction == MotionEvent.ACTION_POINTER_UP || eventAction == MotionEvent.ACTION_UP
                    || eventAction == MotionEvent.ACTION_CANCEL) pinching = false;
            return true;
        }
        final float baseX = (event.getX() - panX) / zoom;
        final float baseY = (event.getY() - panY) / zoom;
        float x = unit((baseX - area.left) / area.width());
        float y = unit((baseY - area.top) / area.height());
        if (tool == CAMERA_START) {
            if (eventAction == MotionEvent.ACTION_DOWN &&
                    (x < map.left || x > map.right || y < map.top || y > map.bottom)) return false;
            x = (float) Math.max(map.left, Math.min(map.right, x));
            y = (float) Math.max(map.top, Math.min(map.bottom, y));
        }
        switch (eventAction) {
            case MotionEvent.ACTION_DOWN -> {
                if (!area.contains(baseX, baseY)) return false;
                getParent().requestDisallowInterceptTouchEvent(true);
                if ((tool == 0 && !movingJoystick) ||
                    (tool == 2 && (!placingAction || selected < 0 || selected >= map.actions.size()))) return true;
                if (tool == 0) {
                    dragStartX = map.x; dragStartY = map.y;
                } else if (tool == 2) {
                    Keymap.Action action = map.actions.get(selected);
                    dragStartX = action.x; dragStartY = action.y;
                }
                tracking = true; x0 = x1 = x; y0 = y1 = y;
                return true;
            }
            case MotionEvent.ACTION_MOVE -> {
                if (!tracking) return true;
                x1 = x; y1 = y;
                if (tool == 0) setJoystickCenter(x, y);
                else if (tool == 2 && selected >= 0 && selected < map.actions.size()) {
                    Keymap.Action action = map.actions.get(selected);
                    if (action.placed) { action.x = x; action.y = y; }
                }
                invalidate(); return true;
            }
            case MotionEvent.ACTION_UP -> {
                if (!tracking) return true;
                tracking = false; performClick();
                int newlyPlaced = -1;
                if (tool == 0) {
                    setJoystickCenter(x, y);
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
            case MotionEvent.ACTION_CANCEL -> { cancelTracking(); invalidate(); return true; }
        }
        return true;
    }
    @Override public boolean performClick() { return super.performClick(); }
}
