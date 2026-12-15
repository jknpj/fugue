package io.github.toomykins.fugue;

import android.app.Activity;
import android.content.Context;
import android.graphics.Insets;
import android.graphics.Rect;
import android.os.Build;
import android.os.Looper;
import android.util.DisplayMetrics;
import android.util.TypedValue;
import android.view.View;
import android.view.Window;
import android.view.WindowInsets;
import android.view.WindowManager;
import android.view.WindowMetrics;

import java.lang.reflect.Field;
import java.lang.reflect.Method;
import java.util.Locale;
import java.util.Map;
import java.util.concurrent.CountDownLatch;
import java.util.concurrent.TimeUnit;

/**
 * Android-only startup metrics for Fugue's fit-to-screen scaling, called before QApplication from native code.
 *
 * Returns "usableW,usableH,fullW,fullH,density,insetL,insetT,insetR,insetB,contentW,contentH,path" in physical pixels
 * (density as a float). API 30+ uses WindowManager WindowMetrics/WindowInsets (system bars + display cutout) and
 * prefers a laid-out Activity content view when available; older APIs or failures fall back to DisplayMetrics minus
 * status/navigation bar resource dimensions. The Activity is found through Qt's own QtNative.activity() (reflection,
 * app class, allowed) with an Application-context fallback, so no Qt platform globals are needed before QApplication.
 */
public final class FugueAndroidMetrics {
    private FugueAndroidMetrics() {}

    public static String usableMetrics() {
        final Activity activity = findQtActivity();
        if (activity != null) {
            if (Looper.myLooper() == Looper.getMainLooper()) {
                try {
                    return compute(activity);
                } catch (Throwable ignored) {
                    return "";
                }
            }
            final String[] out = new String[1];
            final CountDownLatch done = new CountDownLatch(1);
            activity.runOnUiThread(() -> {
                try {
                    out[0] = compute(activity);
                } catch (Throwable ignored) {
                    out[0] = null;
                } finally {
                    done.countDown();
                }
            });
            try {
                if (!done.await(2, TimeUnit.SECONDS)) return "";
            } catch (InterruptedException e) {
                Thread.currentThread().interrupt();
                return "";
            }
            return out[0] == null ? "" : out[0];
        }
        Context ctx = null;
        try {
            Class<?> at = Class.forName("android.app.ActivityThread");
            Method current = at.getMethod("currentApplication");
            Object app = current.invoke(null);
            if (app instanceof Context) ctx = (Context) app;
        } catch (Throwable ignored) {
        }
        if (ctx == null) return "";
        try {
            return compute(ctx);
        } catch (Throwable ignored) {
            return "";
        }
    }

    private static Activity findQtActivity() {
        try {
            Class<?> qtNative = Class.forName("org.qtproject.qt.android.QtNative");
            Method activity = qtNative.getDeclaredMethod("activity");
            activity.setAccessible(true);
            Object a = activity.invoke(null);
            if (a instanceof Activity && !((Activity) a).isFinishing()) return (Activity) a;
        } catch (Throwable ignored) {
        }
        // Some Qt versions keep QtNative package-private fields differently; try ActivityThread's records as a fallback.
        try {
            Class<?> at = Class.forName("android.app.ActivityThread");
            Method current = at.getMethod("currentActivityThread");
            Object thread = current.invoke(null);
            if (thread != null) {
                Field activities = at.getDeclaredField("mActivities");
                activities.setAccessible(true);
                Object value = activities.get(thread);
                if (value instanceof Map) {
                    for (Object record : ((Map<?, ?>) value).values()) {
                        if (record == null) continue;
                        Field f = record.getClass().getDeclaredField("activity");
                        f.setAccessible(true);
                        Object a = f.get(record);
                        if (a instanceof Activity && !((Activity) a).isFinishing()) return (Activity) a;
                    }
                }
            }
        } catch (Throwable ignored) {
        }
        return null;
    }

    private static String compute(Context ctx) {
        DisplayMetrics dm = ctx.getResources().getDisplayMetrics();
        double density = dm.density > 0.0f ? (double) dm.density : Math.max(1.0, dm.densityDpi / 160.0);
        int fullW = dm.widthPixels > 0 ? dm.widthPixels : 0;
        int fullH = dm.heightPixels > 0 ? dm.heightPixels : 0;
        int usableW = fullW;
        int usableH = fullH;
        int insetL = 0, insetT = 0, insetR = 0, insetB = 0;
        int contentW = 0, contentH = 0;
        String path = "displaymetrics";

        if (Build.VERSION.SDK_INT >= 30) {
            try {
                WindowManager wm = (WindowManager) ctx.getSystemService(Context.WINDOW_SERVICE);
                if (wm != null) {
                    WindowMetrics metrics = null;
                    try {
                        if (ctx instanceof Activity) metrics = wm.getCurrentWindowMetrics();
                    } catch (Throwable ignored) {
                    }
                    if (metrics == null) {
                        try {
                            metrics = wm.getMaximumWindowMetrics();
                            path = "windowmetrics-maximum";
                        } catch (Throwable ignored) {
                        }
                    } else {
                        path = "windowmetrics-current";
                    }
                    if (metrics != null) {
                        Rect bounds = metrics.getBounds();
                        WindowInsets wi = metrics.getWindowInsets();
                        if (bounds.width() > 0 && bounds.height() > 0) {
                            if (wi != null) {
                                Insets bars = wi.getInsets(WindowInsets.Type.systemBars()
                                        | WindowInsets.Type.displayCutout());
                                insetL = bars.left;
                                insetT = bars.top;
                                insetR = bars.right;
                                insetB = bars.bottom;
                            }
                            int uw = bounds.width() - insetL - insetR;
                            int uh = bounds.height() - insetT - insetB;
                            if (uw > 0 && uh > 0) {
                                usableW = uw;
                                usableH = uh;
                            }
                        }
                    }
                }
            } catch (Throwable ignored) {
            }
        }

        // A laid-out Activity content view is the most accurate available content area (it also excludes an action/title
        // bar if a theme still has one). Only trust it when it is smaller than the WindowMetrics-derived area: an
        // edge-to-edge layout can include system bars and must not make the fit larger.
        if (ctx instanceof Activity) {
            try {
                Activity activity = (Activity) ctx;
                View content = activity.findViewById(android.R.id.content);
                if (content != null && content.getWidth() > 0 && content.getHeight() > 0) {
                    contentW = content.getWidth();
                    contentH = content.getHeight();
                    if (contentW <= fullW && contentH <= fullH && contentW <= usableW && contentH <= usableH) {
                        usableW = contentW;
                        usableH = contentH;
                        path = path + "+content";
                    }
                }
                if (!path.contains("+content") && (path.equals("displaymetrics") || path.startsWith("windowmetrics"))) {
                    // If an action bar is still present despite the manifest theme, reserve its height conservatively.
                    try {
                        boolean hasActionBar = false;
                        android.app.ActionBar ab = activity.getActionBar();
                        if (ab != null) {
                            hasActionBar = true;
                        } else {
                            TypedValue want = new TypedValue();
                            TypedValue noTitle = new TypedValue();
                            boolean actionBarAttr = activity.getTheme().resolveAttribute(
                                    android.R.attr.windowActionBar, want, true) && want.data != 0;
                            boolean noTitleAttr = activity.getTheme().resolveAttribute(
                                    android.R.attr.windowNoTitle, noTitle, true) && noTitle.data != 0;
                            hasActionBar = actionBarAttr && !noTitleAttr;
                        }
                        if (hasActionBar) {
                            TypedValue tv = new TypedValue();
                            if (activity.getTheme().resolveAttribute(android.R.attr.actionBarSize, tv, true)) {
                                int bar = TypedValue.complexToDimensionPixelSize(tv.data, dm);
                                if (bar > 0 && bar < usableH) {
                                    usableH -= bar;
                                    path = path + "+actionbar";
                                }
                            }
                        }
                    } catch (Throwable ignored) {
                    }
                }
            } catch (Throwable ignored) {
            }
        }

        // API < 30 or WindowMetrics unavailable: subtract the platform status/navigation bar resource sizes.
        if (path.equals("displaymetrics") && fullW > 0 && fullH > 0) {
            int status = dimensionPx(ctx, "status_bar_height");
            int nav = dimensionPx(ctx, "navigation_bar_height");
            if (status > 0 && status < usableH) {
                insetT = status;
                usableH -= status;
                path = "displaymetrics-est";
            }
            if (nav > 0 && nav < usableH) {
                insetB = nav;
                usableH -= nav;
                path = "displaymetrics-est";
            }
        }

        return String.format(Locale.US, "%d,%d,%d,%d,%.4f,%d,%d,%d,%d,%d,%d,%s",
                usableW, usableH, fullW, fullH, density, insetL, insetT, insetR, insetB,
                contentW, contentH, path);
    }

    private static int dimensionPx(Context ctx, String name) {
        try {
            int id = ctx.getResources().getIdentifier(name, "dimen", "android");
            if (id != 0) return ctx.getResources().getDimensionPixelSize(id);
        } catch (Throwable ignored) {
        }
        return 0;
    }
}
