package org.uuu.flashtool;

import android.content.SharedPreferences;
import android.os.Build;
import android.os.SystemClock;
import android.view.View;
import android.view.WindowInsets;
import android.view.inputmethod.InputMethodManager;

/**
 * Qt activity that keeps a static reference for the native bridge and lets the
 * app consume the system Back button first:
 *  - while the soft keyboard is open: Back only hides the keyboard, the open
 *    page/modal stays;
 *  - otherwise: if an in-window modal/page is open, it closes it;
 *  - otherwise Back behaves normally (sends the app to the background).
 */
public class MainActivity extends org.qtproject.qt.android.bindings.QtActivity {
    static MainActivity instance;

    private boolean imeListenerRegistered = false;
    private boolean imeVisible = false;
    private long imeHiddenAt = 0;

    private static native boolean nativeBack();

    @Override
    protected void onResume() {
        super.onResume();
        instance = this;
        // One-time prompt for the all-files access permission used to map SAF
        // picks to real paths (otherwise libuuu needs a costly copy fallback).
        if (!StorageBridge.hasAccess(this)) {
            SharedPreferences prefs = getSharedPreferences("uuu", MODE_PRIVATE);
            if (!prefs.getBoolean("storageAsked", false)) {
                prefs.edit().putBoolean("storageAsked", true).apply();
                StorageBridge.requestAccess(this);
            }
        }
        if (!imeListenerRegistered) {
            imeListenerRegistered = true;
            final View decor = getWindow().getDecorView();
            decor.getViewTreeObserver().addOnGlobalLayoutListener(() -> {
                boolean now = isKeyboardVisible();
                if (imeVisible && !now)
                    imeHiddenAt = SystemClock.uptimeMillis();
                imeVisible = now;
            });
        }
    }

    private boolean isKeyboardVisible() {
        if (Build.VERSION.SDK_INT >= 30) {
            View decor = getWindow().getDecorView();
            WindowInsets insets = decor.getRootWindowInsets();
            return insets != null && insets.isVisible(WindowInsets.Type.ime());
        }
        return false;
    }

    private boolean handleBack() {
        final long now = SystemClock.uptimeMillis();
        // The system hides the IME first and may deliver the same back gesture
        // to the activity right after; treat that as a keyboard-only back.
        final boolean keyboardBack = isKeyboardVisible()
                || (imeHiddenAt != 0 && now - imeHiddenAt < 300);
        if (keyboardBack) {
            View focus = getCurrentFocus();
            InputMethodManager imm =
                    (InputMethodManager) getSystemService(INPUT_METHOD_SERVICE);
            if (imm != null) {
                if (focus != null)
                    imm.hideSoftInputFromWindow(focus.getWindowToken(), 0);
                else
                    imm.hideSoftInputFromWindow(getWindow().getDecorView().getWindowToken(), 0);
            }
            if (focus != null)
                focus.clearFocus();
            imeHiddenAt = now;
            return true;
        }
        return nativeBack();
    }

    @Override
    public void onBackPressed() {
        if (handleBack())
            return;
        super.onBackPressed();
    }

    @Override
    protected void onActivityResult(int requestCode, int resultCode, android.content.Intent data) {
        FilePickerBridge.onActivityResult(this, requestCode, resultCode, data);
        super.onActivityResult(requestCode, resultCode, data);
    }

    @Override
    public boolean onKeyDown(int keyCode, android.view.KeyEvent event) {
        if (keyCode == android.view.KeyEvent.KEYCODE_BACK && handleBack())
            return true;
        return super.onKeyDown(keyCode, event);
    }
}
