
package local.phonemirror.viewer;
import java.nio.file.Files;
import java.nio.file.Path;
final class WireCheck {
    public static void main(String[] args) throws Exception {
        for (boolean dual : new boolean[]{false, true}) {
            Keymap map = new Keymap(2800, 1968);
            map.rotation = 1;
            map.cameraStart = new Keymap.CameraStart(.2, .2, .5, .5);
            if (dual) map.gainY = 2;
            var esc = new Keymap.Action("Esc"); esc.ruleType = 3;
            var early = new Keymap.Action("H");
            var first = new Keymap.Action("H", .3, .4, 0); first.ruleType = 3;
            var macro = new Keymap.Action(Character.toString(183)); macro.ruleType = 8;
            macro.steps.add(2);
            map.actions.add(early); map.actions.add(esc); map.actions.add(first); map.actions.add(macro);
            early.placed = true; early.x = .6; early.y = .7;
            assert map.orderNewPlacement(0) == 2;
            assert map.actions.get(1) == first && map.actions.get(2) == early && macro.steps.get(0) == 1;
            var copy = map.copy();
            assert !copy.actions.get(0).placed && !copy.actions.get(3).placed;
            byte[] wire = copy.wire();
            assert wire[0] == (dual ? 16 : 15);
            Files.write(Path.of(args[0], dual ? "dual.bin" : "single.bin"), wire);
            copy.touchRateHz = 250;
            byte[] rateWire = copy.wire();
            assert rateWire[0] == (dual ? 18 : 17);
            assert rateWire.length == wire.length + 2;
            Files.write(Path.of(args[0], dual ? "rate-dual.bin" : "rate-single.bin"), rateWire);
        }
    }
}
