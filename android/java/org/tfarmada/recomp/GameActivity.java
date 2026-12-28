package org.tfarmada.recomp;

import android.app.Activity;
import android.content.ActivityNotFoundException;
import android.content.Context;
import android.content.Intent;
import android.net.Uri;
import android.os.Bundle;
import android.os.Environment;
import android.os.PowerManager;
import android.os.Process;
import android.provider.Settings;
import android.util.Log;
import android.view.Display;
import android.view.InputDevice;
import android.view.KeyEvent;
import android.view.Surface;
import android.view.SurfaceHolder;
import android.view.ViewGroup;

import org.libsdl.app.SDLActivity;
import org.libsdl.app.TouchJoystick;

/** The game's activity: SDL's, with the touch controls over the picture. */
public class GameActivity extends SDLActivity {
    private TouchControls mControls;
    /** The rate last asked for the window's surface (0: none, or the surface is another one since). */
    private static volatile float sAsked;

    /** 1: the game's window is there; 2: the F1 menu or the setup screen is open; 4: the setup screen (android_main.cpp). */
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
        sAsked = 0.0f;
        if (mSurface != null) {
            mSurface.getHolder().addCallback(new SurfaceHolder.Callback() {
                @Override
                public void surfaceCreated(SurfaceHolder h) {
                    sAsked = 0.0f;
                }

                @Override
                public void surfaceChanged(SurfaceHolder h, int format, int width, int height) {
                    sAsked = 0.0f; // (the phone folded or opened: another screen, with rates of its own)
                }

                @Override
                public void surfaceDestroyed(SurfaceHolder h) {
                    sAsked = 0.0f;
                }
            });
        }
    }

    /**
     * The screen's refresh now, in Hz, after asking for what the game's frame rate limit needs (0: the most the screen can do).
     * Android holds a game at 60 unless it asks. Called from the game's thread about once a second. Above the 16th bit: how
     * hot the phone is (PowerManager's thermal status; 2 and up: the phone slows itself down).
     */
    public static int screenRate(int limit) {
        final GameActivity a = (GameActivity) getContext();
        final Display d = a == null ? null : a.getDisplay();
        if (d == null) {
            return 0;
        }
        float most = 60.0f;
        final Display.Mode now = d.getMode();
        for (Display.Mode m : d.getSupportedModes()) {
            if (m.getPhysicalWidth() == now.getPhysicalWidth() && m.getPhysicalHeight() == now.getPhysicalHeight()) {
                most = Math.max(most, m.getRefreshRate());
            }
        }
        final float ask = limit <= 0 ? most : Math.min(most, Math.max(60.0f, limit));
        final Surface s = mSurface == null ? null : mSurface.getHolder().getSurface();
        if (s != null && s.isValid() && ask != sAsked) {
            try {
                s.setFrameRate(ask, Surface.FRAME_RATE_COMPATIBILITY_DEFAULT, Surface.CHANGE_FRAME_RATE_ALWAYS);
                sAsked = ask;
                Log.i("TransformersArmada", "screen: asked for " + ask + " Hz of up to " + most + ", it was at " + d.getRefreshRate());
            } catch (IllegalStateException | IllegalArgumentException e) {
                Log.i("TransformersArmada", "screen: " + e); // (the surface went away meanwhile: asked again on the next one)
            }
        }
        final PowerManager power = (PowerManager) a.getSystemService(Context.POWER_SERVICE);
        final int heat = power == null ? 0 : power.getCurrentThermalStatus();
        return Math.round(d.getRefreshRate()) | heat << 16;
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

    // ---- for the setup screen (android/setup_android.cpp, from a thread of its own): SetupFiles does the work ----
    public static int setupOpen(String address) {
        return SetupFiles.open(getContext(), address);
    }

    /** Whether the player lets the app read the phone's files (Downloads, for the setup screen). */
    public static boolean setupCanSearch() {
        return Environment.isExternalStorageManager();
    }

    /** The phone's own page where that is allowed. */
    public static void setupAskSearch() {
        final Activity a = (Activity) getContext();
        a.runOnUiThread(new Runnable() {
            @Override
            public void run() {
                try {
                    a.startActivity(new Intent(Settings.ACTION_MANAGE_APP_ALL_FILES_ACCESS_PERMISSION, Uri.fromParts("package", a.getPackageName(), null)));
                } catch (ActivityNotFoundException x) {
                    a.startActivity(new Intent(Settings.ACTION_MANAGE_ALL_FILES_ACCESS_PERMISSION));
                }
            }
        });
    }

    public static String setupZip(String address, String folder) {
        return SetupFiles.zip(getContext(), address, folder);
    }

    public static String setupManual(String address, String folder) {
        return SetupFiles.manual(getContext(), address, folder);
    }

    public static String setupFilm(String address, String file) {
        return SetupFiles.film(getContext(), address, file);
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
