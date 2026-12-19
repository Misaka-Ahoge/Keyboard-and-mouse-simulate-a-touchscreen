package local.phonemirror.cursor;

import android.app.PendingIntent;
import android.content.Context;
import android.content.Intent;
import android.hardware.usb.*;
import local.phonemirror.shared.UsbPreset;

record CursorDevice(UsbDevice device, UsbInterface data, UsbEndpoint input, UsbEndpoint output) {
    static CursorDevice find(UsbManager manager) {
        if (manager == null) return null;
        for (UsbDevice d : manager.getDeviceList().values()) {
            // Real touchscreens can use the same IDs. Also require the
            // board's HID + vendor bulk pair and check the name if available.
            if (UsbPreset.find(d.getVendorId(), d.getProductId()) == null) continue;
            String product = d.getProductName();
            if (product != null && !product.isEmpty() && !"USB Touchscreen".equals(product)) continue;
            boolean hid = false;
            CursorDevice found = null;
            for (int i = 0; i < d.getInterfaceCount(); i++) {
                UsbInterface iface = d.getInterface(i);
                if (iface.getInterfaceClass() == UsbConstants.USB_CLASS_HID) hid = true;
                if (iface.getInterfaceClass() != UsbConstants.USB_CLASS_VENDOR_SPEC ||
                        iface.getInterfaceSubclass() != 0 || iface.getInterfaceProtocol() != 0 ||
                        iface.getEndpointCount() != 2) continue;
                UsbEndpoint in = null, out = null;
                for (int j = 0; j < 2; j++) {
                    UsbEndpoint ep = iface.getEndpoint(j);
                    if (ep.getType() != UsbConstants.USB_ENDPOINT_XFER_BULK) continue;
                    if (ep.getDirection() == UsbConstants.USB_DIR_IN) in = ep;
                    else out = ep;
                }
                if (in != null && out != null) found = new CursorDevice(d, iface, in, out);
            }
            if (hid && found != null) return found;
        }
        return null;
    }

    void request(Context context, String action) {
        // The receiver rechecks the actual grant with UsbManager.
        Intent result = new Intent(action).setPackage(context.getPackageName());
        context.getSystemService(UsbManager.class).requestPermission(device,
                PendingIntent.getBroadcast(context, device.getDeviceId(), result, PendingIntent.FLAG_IMMUTABLE));
    }
}
