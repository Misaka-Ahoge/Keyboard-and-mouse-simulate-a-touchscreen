package local.phonemirror.shared;

import java.util.Locale;

public enum UsbPreset {
    ILITEK("ILITEK（默认）", 0x222a, 0x0001),
    GENERAL_TOUCH("General Touch", 0x0dfc, 0x0100),
    EGALAX("eGalax", 0x0eef, 0x480d),
    ESP32("ESP32-S3（原始）", 0x303a, 0x1001);

    private final int vid, pid;
    public final String label;
    public final String ids;

    UsbPreset(String name, int vid, int pid) {
        this.vid = vid;
        this.pid = pid;
        ids = String.format(Locale.ROOT, "%04X:%04X", vid, pid);
        label = name + "  " + ids;
    }

    public static UsbPreset find(int vid, int pid) {
        for (UsbPreset preset : values())
            if (preset.vid == vid && preset.pid == pid) return preset;
        return null;
    }

    public byte[] command() {
        return new byte[]{'U', 'S', 'B', 1, (byte)vid, (byte)(vid >> 8), (byte)pid, (byte)(pid >> 8)};
    }

    public static UsbPreset fromCommand(byte[] bytes) {
        if (bytes.length != 8 || bytes[0] != 'U' || bytes[1] != 'S' || bytes[2] != 'B' || bytes[3] != 1)
            return null;
        return find((bytes[4] & 255) | ((bytes[5] & 255) << 8), (bytes[6] & 255) | ((bytes[7] & 255) << 8));
    }
}
