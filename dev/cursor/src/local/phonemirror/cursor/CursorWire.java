package local.phonemirror.cursor;

final class CursorWire {
    static final int SIZE = 16, LIMIT = 32767;
    private final int session;
    private int generation = -1;

    CursorWire(int session) { this.session = session; }

    private static byte checksum(byte[] data, int off) {
        byte sum = 0;
        for (int i = 0; i < SIZE - 1; i++) sum ^= data[off+i];
        return sum;
    }

    private static int u16(byte[] data, int off) {
        return (data[off] & 255) | ((data[off+1] & 255) << 8);
    }

    record Report(boolean visible, boolean down, int rotation, int x, int y, int generation) {}

    Report parse(byte[] data, int off) {
        if (off < 0 || data.length - off < SIZE || data[off] != 'P' || data[off+1] != 'C' ||
                data[off+2] != 2 || data[off+15] != checksum(data, off) ||
                (u16(data, off+4) | u16(data, off+6) << 16) != session) return null;
        int flags = data[off+3] & 255, rotation = data[off+8] & 255;
        int x = u16(data, off+9), y = u16(data, off+11);
        if (flags > 3 || flags == 2 || rotation > 3 || x > LIMIT || y > LIMIT) return null;
        return new Report(flags != 0, flags == 3, rotation, x, y, u16(data, off+13));
    }

    boolean acknowledge(int next) {
        boolean changed = generation != next;
        generation = next;
        return changed;
    }

    byte[] screen(byte[] dimensions) {
        byte[] data = new byte[SIZE];
        data[0] = 'P'; data[1] = 'M'; data[2] = 2;
        data[3] = (byte)(dimensions == null ? 2 : generation < 0 ? 0 : 1);
        for (int i = 0; i < 4; i++) data[4+i] = (byte)(session >>> (8*i));
        if (dimensions != null) System.arraycopy(dimensions, 1, data, 8, 5);
        data[13] = (byte)generation;
        data[14] = (byte)(generation >>> 8);
        data[15] = checksum(data, 0);
        return data;
    }
}
