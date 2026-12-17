package org.uuu.flashtool;

import android.app.Activity;
import android.content.Context;
import android.content.Intent;
import android.net.Uri;
import android.os.Build;
import android.os.Environment;
import android.provider.Settings;

/**
 * Shared-storage access for firmware images.
 *
 * Android 11+ blocks direct file paths unless the app has "All files access"
 * (MANAGE_EXTERNAL_STORAGE, granted from the system settings screen). On older
 * versions the READ_EXTERNAL_STORAGE runtime permission is enough.
 */
public final class StorageBridge {
    private StorageBridge() {}

    public static boolean hasAccess(Context context) {
        if (context == null) return false;
        if (Build.VERSION.SDK_INT >= 30)
            return Environment.isExternalStorageManager();
        return context.checkSelfPermission("android.permission.READ_EXTERNAL_STORAGE")
                == android.content.pm.PackageManager.PERMISSION_GRANTED;
    }

    /** Paints the status/navigation bars with the app background and picks icon contrast. */
    public static void setSystemBars(Context context, int color, boolean darkIcons) {
        Activity activity = (context instanceof Activity) ? (Activity) context
                : MainActivity.instance;
        if (activity == null) return;
        final Activity act = activity;
        act.runOnUiThread(() -> {
            try {
                android.view.Window window = act.getWindow();
                window.setStatusBarColor(color);
                window.setNavigationBarColor(color);
                android.view.View decor = window.getDecorView();
                if (Build.VERSION.SDK_INT >= 30) {
                    android.view.WindowInsetsController controller = window.getInsetsController();
                    if (controller != null) {
                        int appearance = darkIcons
                                ? (android.view.WindowInsetsController.APPEARANCE_LIGHT_STATUS_BARS
                                   | android.view.WindowInsetsController.APPEARANCE_LIGHT_NAVIGATION_BARS)
                                : 0;
                        int mask = android.view.WindowInsetsController.APPEARANCE_LIGHT_STATUS_BARS
                                | android.view.WindowInsetsController.APPEARANCE_LIGHT_NAVIGATION_BARS;
                        controller.setSystemBarsAppearance(appearance, mask);
                    }
                } else {
                    int flags = darkIcons ? android.view.View.SYSTEM_UI_FLAG_LIGHT_STATUS_BAR : 0;
                    if (Build.VERSION.SDK_INT >= 27 && darkIcons)
                        flags |= android.view.View.SYSTEM_UI_FLAG_LIGHT_NAVIGATION_BAR;
                    decor.setSystemUiVisibility(darkIcons ? flags : 0);
                }
            } catch (Exception ignored) {
            }
        });
    }

    /** Opens the system screen where the user grants all-files access. */
    public static void requestAccess(Context context) {
        if (context == null) return;
        try {
            if (Build.VERSION.SDK_INT >= 30) {
                Intent intent = new Intent(Settings.ACTION_MANAGE_APP_ALL_FILES_ACCESS_PERMISSION);
                intent.setData(Uri.parse("package:" + context.getPackageName()));
                intent.addFlags(Intent.FLAG_ACTIVITY_NEW_TASK);
                context.startActivity(intent);
            } else if (context instanceof Activity) {
                ((Activity) context).requestPermissions(
                        new String[]{"android.permission.READ_EXTERNAL_STORAGE"}, 7001);
            }
        } catch (Exception ignored) {
        }
    }
}
