package local.phonemirror.viewer;

import android.content.ContentResolver;
import android.graphics.Bitmap;
import android.graphics.BitmapFactory;
import android.graphics.ImageDecoder;
import android.net.Uri;
import android.util.AtomicFile;
import android.util.Base64;
import java.io.*;
import java.nio.charset.StandardCharsets;

final class LayoutFiles {
    private static final int MAX_FILE = 48 * 1024 * 1024;
    private final File folder;
    private final ContentResolver resolver;
    LayoutFiles(File folder, ContentResolver resolver) { this.folder = folder; this.resolver = resolver; }
    String[] names() {
        String[] names = folder.list((path, name) -> name.endsWith(".json") && !name.startsWith("."));
        if (names == null) return new String[0];
        java.util.Arrays.sort(names);
        return names;
    }
    Keymap load(String name) throws Exception {
        try (InputStream in = new AtomicFile(new File(folder, name)).openRead()) { return Keymap.parse(read(in)); }
    }
    void save(String name, Keymap map) throws Exception {
        String text = map.json().toString();
        if (!folder.isDirectory() && !folder.mkdirs()) throw new IOException("storage unavailable");
        AtomicFile file = new AtomicFile(new File(folder, name));
        FileOutputStream stream = file.startWrite();
        try { stream.write(text.getBytes(StandardCharsets.UTF_8)); file.finishWrite(stream); }
        catch (IOException error) { file.failWrite(stream); throw error; }
    }
    boolean exists(String name) { return new File(folder, name).isFile(); }
    Keymap read(Uri uri) throws Exception {
        try (InputStream in = resolver.openInputStream(uri)) { return Keymap.parse(read(in)); }
    }
    void export(Uri uri, Keymap map) throws Exception {
        try (OutputStream out = resolver.openOutputStream(uri, "wt")) {
            if (out == null) throw new IOException("document unavailable");
            out.write(map.json().toString(2).getBytes(StandardCharsets.UTF_8));
        }
    }
    private static String read(InputStream in) throws IOException {
        if (in == null) throw new IOException("document unavailable");
        byte[] data = in.readNBytes(MAX_FILE + 1);
        if (data.length > MAX_FILE) throw new IOException("document too large");
        return new String(data, StandardCharsets.UTF_8);
    }
    static Bitmap preview(Keymap map) {
        if (map.screenshot == null || map.screenshot.length() > MAX_FILE) return null;
        try {
            byte[] data = Base64.decode(map.screenshot, Base64.DEFAULT);
            BitmapFactory.Options options = new BitmapFactory.Options();
            options.inJustDecodeBounds = true;
            BitmapFactory.decodeByteArray(data, 0, data.length, options);
            if (options.outWidth != map.width || options.outHeight != map.height) return null;
            int sample = 1;
            while (Math.max(map.width, map.height) / sample > 2450) sample *= 2;
            options.inSampleSize = sample; options.inJustDecodeBounds = false;
            return BitmapFactory.decodeByteArray(data, 0, data.length, options);
        } catch (IllegalArgumentException error) { return null; }
    }
    record Screenshot(Bitmap bitmap, String encoded) { }
    Screenshot image(Uri uri) throws IOException {
        Bitmap picture = ImageDecoder.decodeBitmap(ImageDecoder.createSource(resolver, uri), (decoder, info, src) -> {
            int w = info.getSize().getWidth(), h = info.getSize().getHeight();
            double ratio = Math.min(1., Math.min(3840. / Math.max(w, h), Math.sqrt(8_000_000. / ((double) w * h))));
            decoder.setTargetSize(Math.max(1, (int)Math.round(w*ratio)), Math.max(1, (int)Math.round(h*ratio)));
            decoder.setAllocator(ImageDecoder.ALLOCATOR_SOFTWARE);
        });
        ByteArrayOutputStream out = new ByteArrayOutputStream();
        if (!picture.compress(Bitmap.CompressFormat.PNG, 100, out)) throw new IOException("image unavailable");
        return new Screenshot(picture, Base64.encodeToString(out.toByteArray(), Base64.NO_WRAP));
    }
}
