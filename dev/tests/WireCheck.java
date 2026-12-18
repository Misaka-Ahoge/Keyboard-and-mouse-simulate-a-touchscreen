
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
            assert copy.multiplePoints("H");
            assert copy.tapGap("H").equals(new Keymap.TapGap(10, 10));
            assert !new Keymap.TapGap(9, 10).valid();
            assert !new Keymap.TapGap(10, 5001).valid();
            assert !new Keymap.TapGap(80, 50).valid();
            var custom = copy.copy();
            custom.setTapGap("H", new Keymap.TapGap(5000, 5000));
            custom.actions.add(new Keymap.Action("J", .2, .3, 0));
            custom.actions.add(new Keymap.Action("J", .4, .5, 0));
            custom.actions.add(new Keymap.Action("J", .6, .7, 0));
            custom.setTapGap("J", new Keymap.TapGap(30, 80));
            byte[] timed = custom.copy().wire();
            assert timed[0] == (dual ? 20 : 19);
            assert timed.length == rateWire.length + 21 + 11;
            Files.write(Path.of(args[0], dual ? "tap-dual.bin" : "tap-single.bin"), timed);
            if (args.length > 1) {
                var parsed = Keymap.parse(custom.json().toString());
                assert java.util.Arrays.equals(timed, parsed.wire());
                assert java.util.Arrays.equals(rateWire, Keymap.parse(copy.json().toString()).wire());
            }
            custom.actions.subList(4, 7).clear();
            custom.removeUnusedTapGaps();
            assert custom.tapGap("J").equals(Keymap.DEFAULT_TAP_GAP);
            custom.setTapGap("H", Keymap.DEFAULT_TAP_GAP);
            assert java.util.Arrays.equals(custom.wire(), rateWire);
            assert copy.touchRemovalBlock(copy.actions.get(1)) != null; // Macro target
            var drag = new Keymap.Action("F", .2, .5, 0);
            copy.actions.add(drag);
            drag.ruleType = 16;
            assert copy.touchRemovalBlock(drag).contains("鼠标控制触点");
            assert drag.placed && drag.ruleType == 16;
            copy.wire();
            drag.ruleType = 4;
            assert copy.touchRemovalBlock(drag) != null;
            drag.ruleType = 0;
            assert copy.touchRemovalBlock(drag) == null;
            drag.placed = false;
            copy.wire();
        }
        System.out.println("PASS keymap serialization, tap intervals and touch removal guards");
    }
}
