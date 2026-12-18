package local.phonemirror.cursor;

// Units are tenths of the original speed. Board 2 divides mouse deltas by
// these dimensions and returns the same absolute position it uses for HID.
final class CursorSpeed {
    static final String PREFS = "cursor", KEY = "speedTenths";
    static final int MIN = 5, MAX = 60, DEFAULT = 20;
    private int applied = DEFAULT;
    private boolean dragging;

    static int clamp(int value) {
        return Math.max(MIN, Math.min(MAX, value));
    }

    void setDragging(boolean down) {
        dragging = down;
    }

    private int dimension(int pixels) {
        return Math.max(1, Math.min(65535, Math.round(pixels * 10f / applied)));
    }

    byte[] screenPacket(int width, int height, int rotation, int requested) {
        // A geometry change ends a touch on the board. Keep the current
        // scale until the board reports that the mouse button is up.
        if (!dragging) applied = clamp(requested);
        int w = dimension(width), h = dimension(height);
        return new byte[]{1, (byte) rotation, (byte) w, (byte) (w >> 8), (byte) h, (byte) (h >> 8)};
    }
}
