package local.phonemirror.cursor;

import java.util.Arrays;
import java.nio.file.Files;
import java.nio.file.Path;
import local.phonemirror.shared.UsbPreset;

final class CursorSpeedCheck {
    static int u16(byte[] packet, int i) {
        return (packet[i] & 255) | ((packet[i + 1] & 255) << 8);
    }

    public static void main(String[] args) throws Exception {
        var speed = new CursorSpeed();
        var wire = new CursorWire(0xfe345678);
        byte[] geometry = speed.screenPacket(1920,1080,0,20);
        if (args.length == 1) {
            try (var out = Files.newOutputStream(Path.of(".build/tests/usb-presets.bin"))) {
                for (UsbPreset preset : UsbPreset.values()) {
                    byte[] command = preset.command();
                    assert UsbPreset.fromCommand(command) == preset;
                    out.write(command);
                }
                assert UsbPreset.find(0x222a, 0x1001) == null;
                assert UsbPreset.fromCommand(new byte[27]) == null;
            }
            try (var out = Files.newOutputStream(Path.of(".build/tests/host-cursor.bin"))) {
                out.write(wire.screen(geometry));
                out.write(wire.screen(null));
            }
            return;
        }
        byte[] board = Files.readAllBytes(Path.of(".build/tests/board-cursor.bin"));
        var state = wire.parse(board,0);
        assert state.visible() && !state.down() && state.rotation() == 0;
        assert state.x() == 16384 && state.y() == 16384;
        assert new CursorWire(0).parse(board,0) == null;
        assert wire.acknowledge(state.generation());
        assert !wire.acknowledge(state.generation());
        assert u16(wire.screen(geometry),13) == state.generation();
        byte[] hidden = board.clone();
        hidden[3] = 0;
        hidden[15] = 0;
        for (int i = 0; i < 15; i++) hidden[15] ^= hidden[i];
        var hiddenState = wire.parse(hidden, 0);
        assert hiddenState != null && !hiddenState.visible();
        var waitingWire = new CursorWire(0xfe345678);
        assert waitingWire.acknowledge(hiddenState.generation());
        byte[] confirmation = waitingWire.screen(geometry);
        assert confirmation[3] == 1 && u16(confirmation,13) == hiddenState.generation();
        board[9] ^= 2;
        assert wire.parse(board,0) == null;
        System.out.println("PASS USB frame exchange Java -> firmware -> Java, stale session and corrupted packet");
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
