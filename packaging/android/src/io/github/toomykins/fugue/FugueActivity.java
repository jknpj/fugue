package io.github.toomykins.fugue;

import android.content.res.Configuration;
import android.media.AudioManager;
import android.os.Bundle;
import android.view.KeyEvent;
import android.view.MotionEvent;
import android.view.View;
import android.view.Window;

import org.qtproject.qt.android.bindings.QtActivity;

/**
 * Fugue's Android activity: QtActivity plus custom theme, gamepad input interception and immersive
 * fullscreen application/reassertion.
 *
 * <p>The theme is set with {@link #setTheme(int)} <b>before</b> {@code super.onCreate()}: QtActivityBase's
 * onCreate otherwise calls {@code setTheme(Theme_DeviceDefault_DayNight)}, which replaces any manifest
 * theme with a light DayNight theme (white status/navigation bars in light mode). Setting FugueTheme here
 * makes Qt mark the theme custom and keep our transparent-bar/dark-window style.
 *
 * <p>Gamepad key/motion events are consumed here before Qt's input delegate sees them; mapped buttons are
 * reported to native Fugue code (app/androidgamepad.cpp) and everything else falls through unchanged.
 */
public class FugueActivity extends QtActivity {
    @Override
    public void onCreate(Bundle savedInstanceState) {
        setTheme(R.style.FugueTheme);
        super.onCreate(savedInstanceState);
        // The hardware volume keys control the media stream the game's audio plays on.
        setVolumeControlStream(AudioManager.STREAM_MUSIC);
        FugueGamepadInput.install(getApplicationContext());
        FugueImeInsets.install(this);
        applyFullscreenNow();
        scheduleFullscreenReapply();
    }

    @Override
    public void onAttachedToWindow() {
        super.onAttachedToWindow();
        applyFullscreenNow();
        scheduleFullscreenReapply();
    }

    @Override
    protected void onResume() {
        super.onResume();
        FugueImeInsets.install(this);
        applyFullscreenNow();
        scheduleFullscreenReapply();
    }

    @Override
    public void onWindowFocusChanged(boolean hasFocus) {
        super.onWindowFocusChanged(hasFocus);
        if (hasFocus) {
            applyFullscreenNow();
            scheduleFullscreenReapply();
        }
    }

    @Override
    public void onConfigurationChanged(Configuration newConfig) {
        super.onConfigurationChanged(newConfig);
        applyFullscreenNow();
        scheduleFullscreenReapply();
    }

    private boolean mBackConsumed;

    /** Back closes the topmost browser popup sheet (through the player-close path); with none open it is untouched. */
    @Override
    public void onBackPressed() {
        if (FugueGamepadInput.backPressed()) return;
        super.onBackPressed();
    }

    @Override
    public boolean dispatchKeyEvent(KeyEvent event) {
        if (event.getKeyCode() == KeyEvent.KEYCODE_BACK) {
            if (event.getAction() == KeyEvent.ACTION_DOWN) {
                if (FugueGamepadInput.hasOpenPopup()) {
                    mBackConsumed = true;
                    return true;
                }
            } else if (event.getAction() == KeyEvent.ACTION_UP && mBackConsumed) {
                mBackConsumed = false;
                FugueGamepadInput.backPressed();
                return true;
            }
        }
        if (FugueGamepadInput.handleKeyEvent(event)) return true;
        return super.dispatchKeyEvent(event);
    }

    @Override
    public boolean dispatchGenericMotionEvent(MotionEvent event) {
        if (FugueGamepadInput.handleMotionEvent(event)) return true;
        return super.dispatchGenericMotionEvent(event);
    }

    private void applyFullscreenNow() {
        try {
            FugueAndroidFullscreen.applyToActivity(this);
        } catch (Throwable ignored) {
        }
    }

    /** Re-applies after the decor exists and after Qt's surface/window setup settles (300 ms delayed race guard). */
    private void scheduleFullscreenReapply() {
        Window window = getWindow();
        View decor = window != null ? window.getDecorView() : null;
        if (decor == null) return;
        decor.post(this::applyFullscreenNow);
        decor.postDelayed(this::applyFullscreenNow, 300);
    }
}
