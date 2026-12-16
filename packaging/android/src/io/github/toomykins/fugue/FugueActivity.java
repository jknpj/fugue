package io.github.toomykins.fugue;

import android.os.Bundle;
import android.view.KeyEvent;
import android.view.MotionEvent;

import org.qtproject.qt.android.bindings.QtActivity;

/**
 * Fugue's Android activity: QtActivity plus gamepad input interception and immersive-fullscreen reassertion.
 *
 * <p>Gamepad key/motion events are consumed here before Qt's input delegate sees them; mapped buttons are reported to
 * native Fugue code (app/androidgamepad.cpp) and everything else falls through to QtActivity unchanged.
 */
public class FugueActivity extends QtActivity {
    @Override
    public void onCreate(Bundle savedInstanceState) {
        super.onCreate(savedInstanceState);
        FugueGamepadInput.install(getApplicationContext());
    }

    @Override
    protected void onResume() {
        super.onResume();
        FugueAndroidFullscreen.applyToActivity(this);
    }

    @Override
    public void onWindowFocusChanged(boolean hasFocus) {
        super.onWindowFocusChanged(hasFocus);
        if (hasFocus) FugueAndroidFullscreen.applyToActivity(this);
    }

    @Override
    public boolean dispatchKeyEvent(KeyEvent event) {
        if (FugueGamepadInput.handleKeyEvent(event)) return true;
        return super.dispatchKeyEvent(event);
    }

    @Override
    public boolean dispatchGenericMotionEvent(MotionEvent event) {
        if (FugueGamepadInput.handleMotionEvent(event)) return true;
        return super.dispatchGenericMotionEvent(event);
    }
}
