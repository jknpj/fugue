package io.github.toomykins.fugue;

import android.app.Activity;
import android.os.Build;
import android.os.Looper;
import android.view.View;
import android.view.Window;
import android.view.WindowInsets;
import android.view.WindowInsetsController;
import android.view.WindowManager;

import java.util.concurrent.CountDownLatch;
import java.util.concurrent.TimeUnit;

/**
 * Android immersive-sticky fullscreen for Fugue's QtActivity.
 *
 * <p>API 30+: WindowInsetsController.hide(statusBars | navigationBars) with
 * BEHAVIOR_SHOW_TRANSIENT_BARS_BY_SWIPE, plus decorFitsSystemWindows(false) while that API is still honored
 * (Android 11-15; Android 16 enforces edge-to-edge and ignores the call). API 28-29: legacy
 * SYSTEM_UI_FLAG_IMMERSIVE_STICKY + fullscreen/hide-nav/layout flags. In both paths the activity opts into drawing
 * under the display cutout (short edges) and keeps the screen on. Called via JNI from the Qt GUI thread; all window
 * work runs on the Android UI thread through QtNative.activity() (same lookup as FugueAndroidMetrics). The soft
 * keyboard still resizes the activity because windowSoftInputMode=adjustResize is untouched.
 */
public final class FugueAndroidFullscreen {
    private FugueAndroidFullscreen() {}

    /** Applies immersive sticky fullscreen and returns the mechanism token for diagnostics. */
    public static String applyFullscreen() {
        final Activity activity = FugueAndroidMetrics.findQtActivity();
        if (activity == null) return "no-activity";
        if (Looper.myLooper() == Looper.getMainLooper()) {
            try {
                return applyToActivity(activity);
            } catch (Throwable t) {
                return "error:" + t.getClass().getSimpleName();
            }
        }
        final String[] out = new String[1];
        final CountDownLatch done = new CountDownLatch(1);
        activity.runOnUiThread(() -> {
            try {
                out[0] = applyToActivity(activity);
            } catch (Throwable t) {
                out[0] = "error:" + t.getClass().getSimpleName();
            } finally {
                done.countDown();
            }
        });
        try {
            if (!done.await(2, TimeUnit.SECONDS)) return "timeout";
        } catch (InterruptedException e) {
            Thread.currentThread().interrupt();
            return "interrupted";
        }
        return out[0] == null ? "empty" : out[0];
    }

    /** Applies fullscreen to a specific activity; also called by FugueActivity on resume/window focus. */
    static String applyToActivity(Activity activity) {
        if (activity == null) return "no-activity";
        Window window = activity.getWindow();
        if (window == null) return "no-window";
        View decor = window.getDecorView();
        if (decor == null) return "no-decor";
        window.addFlags(WindowManager.LayoutParams.FLAG_KEEP_SCREEN_ON);
        applyCutoutShortEdges(window);

        if (Build.VERSION.SDK_INT >= 30) {
            if (Build.VERSION.SDK_INT <= 35) {
                try {
                    window.setDecorFitsSystemWindows(false);
                } catch (Throwable ignored) {
                }
            }
            try {
                WindowInsetsController controller = window.getInsetsController();
                if (controller != null) {
                    controller.setSystemBarsBehavior(WindowInsetsController.BEHAVIOR_SHOW_TRANSIENT_BARS_BY_SWIPE);
                    controller.hide(WindowInsets.Type.statusBars() | WindowInsets.Type.navigationBars());
                    return "windowinsetscontroller-api30";
                }
            } catch (Throwable ignored) {
            }
            applyLegacyFlags(window, decor);
            return "legacy-flags-fallback";
        }

        applyLegacyFlags(window, decor);
        return "legacy-immersive-sticky-api28";
    }

    private static void applyLegacyFlags(Window window, View decor) {
        int flags = View.SYSTEM_UI_FLAG_IMMERSIVE_STICKY
                | View.SYSTEM_UI_FLAG_FULLSCREEN
                | View.SYSTEM_UI_FLAG_HIDE_NAVIGATION
                | View.SYSTEM_UI_FLAG_LAYOUT_STABLE
                | View.SYSTEM_UI_FLAG_LAYOUT_FULLSCREEN
                | View.SYSTEM_UI_FLAG_LAYOUT_HIDE_NAVIGATION;
        decor.setSystemUiVisibility(flags);
        window.addFlags(WindowManager.LayoutParams.FLAG_FULLSCREEN);
    }

    private static void applyCutoutShortEdges(Window window) {
        if (Build.VERSION.SDK_INT < 28) return;
        try {
            WindowManager.LayoutParams attrs = window.getAttributes();
            attrs.layoutInDisplayCutoutMode = WindowManager.LayoutParams.LAYOUT_IN_DISPLAY_CUTOUT_MODE_SHORT_EDGES;
            window.setAttributes(attrs);
        } catch (Throwable ignored) {
        }
    }
}
