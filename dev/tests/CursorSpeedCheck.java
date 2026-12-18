package local.phonemirror.cursor;

import java.util.Arrays;

final class CursorSpeedCheck {
    static int u16(byte[] packet, int i) {
        return (packet[i] & 255) | ((packet[i + 1] & 255) << 8);
    }

    public static void main(String[] args) {
        var speed = new CursorSpeed();
        assert CursorSpeed.DEFAULT == 20;
        for (int rotation = 0; rotation < 4; rotation++) {
            int w = rotation % 2 == 0 ? 1080 : 2800;
            int h = rotation % 2 == 0 ? 2400 : 1968;
            for (int value = 5; value <= 60; value++) {
                byte[] data = speed.screenPacket(w, h, rotation, value);
                assert data.length == 6 && data[0] == 1 && data[1] == rotation;
                // Board normalizes deltas by the two dimensions, overlay scales back to pixels.
                assert Math.abs((double) w / u16(data, 2) - value / 10.0) < .02;
                assert Math.abs((double) h / u16(data, 4) - value / 10.0) < .02;
                if (value == 10) assert w == u16(data, 2) && h == u16(data, 4);
            }
        }
        byte[] first = speed.screenPacket(1920, 1080, 1, CursorSpeed.DEFAULT);
        assert u16(first, 2) == 960 && u16(first, 4) == 540;
        speed.setDragging(true);
        assert Arrays.equals(first, speed.screenPacket(1920, 1080, 1, 40));
        speed.setDragging(false);
        assert u16(speed.screenPacket(1920, 1080, 1, 40), 2) == 480;
        assert u16(speed.screenPacket(1920, 1080, 1, -1), 2) == 3840;
        assert u16(speed.screenPacket(1920, 1080, 1, 100), 2) == 320;
        System.out.println("PASS cursor speed, 56 settings, 4 rotations and drag deferral");
    }
}
