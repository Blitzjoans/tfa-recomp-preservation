package org.tfarmada.recomp;

import android.app.Activity;
import android.content.Intent;
import android.os.Bundle;
import android.os.Process;
import android.view.InputDevice;
import android.view.KeyEvent;
import android.view.ViewGroup;

import org.libsdl.app.SDLActivity;
import org.libsdl.app.TouchJoystick;

/** The game's activity: SDL's, with the touch controls over the picture. */
public class GameActivity extends SDLActivity {
    private TouchControls mControls;

    /** 1: the game's window is there; 2: the F1 menu is open (android_main.cpp). */
    static native int nativeState();

    @Override
    protected String[] getLibraries() {
        return new String[] { "main" }; // (SDL is inside it)
    }

    @Override
    protected void onCreate(Bundle state) {
        super.onCreate(state);
        if (mLayout != null && !mBrokenLibraries) {
            mControls = new TouchControls(this);
            mLayout.addView(mControls, new ViewGroup.LayoutParams(ViewGroup.LayoutParams.MATCH_PARENT, ViewGroup.LayoutParams.MATCH_PARENT));
        }
    }

    @Override
    protected void onPause() {
        if (mControls != null) {
            mControls.letGo();
        }
        super.onPause();
    }

    /** The phone's back button or gesture opens and closes the port's menu (a gamepad's keys go to SDL). */
    @Override
    public boolean dispatchKeyEvent(KeyEvent event) {
        if (event.getKeyCode() == KeyEvent.KEYCODE_BACK
            && (event.getSource() & InputDevice.SOURCE_GAMEPAD) != InputDevice.SOURCE_GAMEPAD) {
            if (event.getAction() == KeyEvent.ACTION_UP && !event.isCanceled()) {
                TouchJoystick.menuKey();
            }
            return true;
        }
        return super.dispatchKeyEvent(event);
    }

    /** The game has ended (called from its thread): the app closed, or started again. */
    public static void leave(final boolean again) {
        final Activity a = (Activity) getContext();
        a.runOnUiThread(new Runnable() {
            @Override
            public void run() {
                if (again) {
                    Intent i = new Intent(a, RestartActivity.class);
                    i.addFlags(Intent.FLAG_ACTIVITY_NEW_TASK);
                    i.putExtra("pid", Process.myPid());
                    a.startActivity(i); // (it ends this process)
                    return;
                }
                a.finishAndRemoveTask();
                Process.killProcess(Process.myPid());
            }
        });
    }
}
