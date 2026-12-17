package org.uuu.flashtool;

import android.app.PendingIntent;
import android.content.BroadcastReceiver;
import android.content.Context;
import android.content.Intent;
import android.content.IntentFilter;
import android.hardware.usb.UsbDevice;
import android.hardware.usb.UsbDeviceConnection;
import android.hardware.usb.UsbInterface;
import android.hardware.usb.UsbManager;
import android.os.Build;
import android.util.Log;

import java.util.ArrayList;
import java.util.HashMap;
import java.util.HashSet;
import java.util.List;
import java.util.Map;
import java.util.Set;

/**
 * USB access for the flashing engine.
 *
 * A normal Android app cannot open /dev/bus/usb directly, so every device goes
 * through android.hardware.usb.UsbManager: the user grants permission once per
 * attach, and the resulting file descriptor is what libusb wraps with
 * libusb_wrap_sys_device(). libuuu then talks to the board through ordinary
 * usbfs ioctls, unchanged.
 *
 * A board re-enumerates between flashing phases (SDP -> fastboot), which is a
 * brand-new UsbDevice from Android's point of view: it needs a fresh permission
 * grant and a fresh fd. The native side re-reads list() every few hundred ms
 * and re-registers whatever appears, so that transition is handled by polling.
 */
public final class UsbBridge {
    private static final String TAG = "UuuUsbBridge";
    private static final String ACTION_USB_PERMISSION = "org.uuu.flashtool.USB_PERMISSION";

    /** VIDs of every phase an i.MX board can show up in; mirrors vendorids.h. */
    private static final int[] FLASH_VIDS = {
            0x1fc9, // NXP SDP/SDPS
            0x15a2, // Freescale / old NXP SDP
            0x0525, // Linux USB gadget (SPL/fastboot)
            0x0483, // STMicroelectronics (fastboot)
            0x18d1, // Google (fastboot)
            0x3016, // Boundary Devices (SPL)
            0x066f, // SigmaTel (i.MX28 recovery)
    };

    private static Context sContext;
    private static UsbManager sManager;
    private static boolean sReceiverReady;

    /** Open connections must stay referenced or the fd is closed under us. */
    private static final Map<String, UsbDeviceConnection> sOpen = new HashMap<>();
    private static final Set<String> sGranted = new HashSet<>();
    private static final Set<String> sRequested = new HashSet<>();

    private UsbBridge() {}

    private static final BroadcastReceiver sReceiver = new BroadcastReceiver() {
        @Override
        public void onReceive(Context context, Intent intent) {
            final String action = intent.getAction();
            if (ACTION_USB_PERMISSION.equals(action)) {
                synchronized (UsbBridge.class) {
                    UsbDevice device = intent.getParcelableExtra(UsbManager.EXTRA_DEVICE);
                    boolean granted = intent.getBooleanExtra(UsbManager.EXTRA_PERMISSION_GRANTED, false);
                    if (device != null) {
                        final String name = device.getDeviceName();
                        sRequested.remove(name);
                        if (granted) sGranted.add(name);
                        else sGranted.remove(name);
                        Log.i(TAG, "permission for " + name + ": " + granted);
                    }
                }
            } else if (UsbManager.ACTION_USB_DEVICE_DETACHED.equals(action)) {
                UsbDevice device = intent.getParcelableExtra(UsbManager.EXTRA_DEVICE);
                if (device != null) {
                    synchronized (UsbBridge.class) {
                        closeLocked(device.getDeviceName());
                        sGranted.remove(device.getDeviceName());
                        sRequested.remove(device.getDeviceName());
                    }
                }
            }
        }
    };

    /** Called from native code with the Android context (Qt's activity context). */
    public static synchronized void init(Context context) {
        if (sContext != null || context == null) return;
        sContext = context.getApplicationContext();
        sManager = (UsbManager) sContext.getSystemService(Context.USB_SERVICE);
        if (!sReceiverReady) {
            IntentFilter filter = new IntentFilter();
            filter.addAction(ACTION_USB_PERMISSION);
            filter.addAction(UsbManager.ACTION_USB_DEVICE_DETACHED);
            try {
                if (Build.VERSION.SDK_INT >= 33)
                    sContext.registerReceiver(sReceiver, filter, Context.RECEIVER_NOT_EXPORTED);
                else
                    sContext.registerReceiver(sReceiver, filter);
                sReceiverReady = true;
            } catch (Exception e) {
                Log.e(TAG, "registerReceiver failed: " + e);
            }
        }
    }

    private static boolean isFlashVid(int vid) {
        for (int v : FLASH_VIDS) if (v == vid) return true;
        return false;
    }

    private static String serialOf(UsbDevice d) {
        try {
            String s = d.getSerialNumber();
            return s == null ? "" : s;
        } catch (SecurityException e) {
            return "";   // needs permission on Android 10+
        }
    }

    private static String jsonEscape(String s) {
        StringBuilder b = new StringBuilder();
        for (char c : s.toCharArray()) {
            switch (c) {
                case '"': b.append("\\\""); break;
                case '\\': b.append("\\\\"); break;
                case '\n': b.append("\\n"); break;
                case '\r': b.append("\\r"); break;
                default: b.append(c);
            }
        }
        return b.toString();
    }

    /**
     * Devices currently attached, as a JSON array. "granted" tells the native
     * side whether it may open the device; when it is false the caller is
     * expected to have called requestPermission() already (or does so now).
     */
    public static synchronized String list() {
        if (sManager == null) return "[]";
        List<UsbDevice> devices;
        try {
            devices = new ArrayList<>(sManager.getDeviceList().values());
        } catch (Exception e) {
            Log.e(TAG, "getDeviceList failed: " + e);
            return "[]";
        }
        StringBuilder json = new StringBuilder("[");
        boolean first = true;
        for (UsbDevice d : devices) {
            if (!isFlashVid(d.getVendorId())) continue;
            if (!first) json.append(',');
            first = false;
            json.append("{\"name\":\"").append(jsonEscape(d.getDeviceName())).append("\"")
                .append(",\"vid\":").append(d.getVendorId())
                .append(",\"pid\":").append(d.getProductId())
                .append(",\"bcd\":").append(d.getVersion())
                .append(",\"serial\":\"").append(jsonEscape(serialOf(d))).append("\"")
                .append(",\"granted\":").append(sManager.hasPermission(d))
                .append("}");
        }
        json.append(']');
        return json.toString();
    }

    /** Asks for permission; the answer arrives asynchronously and shows up in list(). */
    public static synchronized int requestPermission(String deviceName) {
        if (sManager == null) return -1;
        UsbDevice device = findDevice(deviceName);
        if (device == null) return -1;
        if (sManager.hasPermission(device)) { sGranted.add(deviceName); return 0; }
        if (sRequested.contains(deviceName)) return 0;   // dialog already up

        int flags = PendingIntent.FLAG_UPDATE_CURRENT;
        if (Build.VERSION.SDK_INT >= 31) flags |= PendingIntent.FLAG_MUTABLE;
        Intent intent = new Intent(ACTION_USB_PERMISSION).setPackage(sContext.getPackageName());
        PendingIntent pi = PendingIntent.getBroadcast(sContext, 0, intent, flags);
        sManager.requestPermission(device, pi);
        sRequested.add(deviceName);
        return 0;
    }

    /**
     * Opens the device and returns its file descriptor for libusb, or -1.
     * The connection object is kept alive in sOpen — closing it would close the
     * fd that the native engine is using.
     */
    public static synchronized int open(String deviceName) {
        if (sManager == null) return -1;
        UsbDeviceConnection existing = sOpen.get(deviceName);
        if (existing != null) return existing.getFileDescriptor();

        UsbDevice device = findDevice(deviceName);
        if (device == null) { Log.e(TAG, "open: no device " + deviceName); return -1; }
        if (!sManager.hasPermission(device)) { Log.e(TAG, "open: no permission " + deviceName); return -1; }

        UsbDeviceConnection connection;
        try {
            connection = sManager.openDevice(device);
        } catch (Exception e) {
            Log.e(TAG, "openDevice failed: " + e);
            return -1;
        }
        if (connection == null) { Log.e(TAG, "openDevice returned null"); return -1; }

        // Interface 0 is claimed by libusb itself (libuuu claims it right before
        // the first transfer); claiming here too would make that fail with EBUSY.
        sOpen.put(deviceName, connection);
        int fd = connection.getFileDescriptor();
        Log.i(TAG, "opened " + deviceName + " fd=" + fd + " vid=" + device.getVendorId()
                + " pid=" + device.getProductId());
        return fd;
    }

    public static synchronized void close(String deviceName) {
        closeLocked(deviceName);
    }

    public static synchronized void closeAll() {
        for (String name : new ArrayList<>(sOpen.keySet())) closeLocked(name);
    }

    private static void closeLocked(String deviceName) {
        UsbDeviceConnection c = sOpen.remove(deviceName);
        if (c != null) {
            try { c.close(); } catch (Exception ignored) {}
        }
    }

    private static UsbDevice findDevice(String deviceName) {
        if (sManager == null) return null;
        try {
            for (UsbDevice d : sManager.getDeviceList().values())
                if (deviceName.equals(d.getDeviceName())) return d;
        } catch (Exception e) {
            Log.e(TAG, "findDevice failed: " + e);
        }
        return null;
    }

    /**
     * Material You: the system's dynamic palette (derived from the wallpaper on
     * Android 12+). The values are plain platform resources, so no Material
     * Components dependency is needed. Returns 0 when the name is unknown, which
     * lets the caller fall back to its own colours.
     */
    public static synchronized int systemColor(String name) {
        init(null);
        if (sContext == null) return 0;
        try {
            int id = sContext.getResources().getIdentifier(name, "color", "android");
            if (id == 0) return 0;
            return sContext.getColor(id);
        } catch (Exception e) {
            return 0;
        }
    }
}