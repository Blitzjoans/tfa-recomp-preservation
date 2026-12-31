package org.tfarmada.recomp;

import android.app.Activity;
import android.app.GameManager;
import android.content.ActivityNotFoundException;
import android.content.Context;
import android.content.Intent;
import android.content.IntentFilter;
import android.net.Uri;
import android.os.BatteryManager;
import android.os.Bundle;
import android.os.Environment;
import android.os.PowerManager;
import android.os.Process;
import android.os.SystemClock;
import android.provider.Settings;
import android.util.Log;
import android.view.Display;
import android.view.InputDevice;
import android.view.KeyEvent;
import android.view.MotionEvent;
import android.view.Surface;
import android.view.SurfaceHolder;
import android.view.SurfaceView;
import android.view.ViewGroup;
import android.view.WindowManager;

import org.libsdl.app.Desk;
import org.libsdl.app.SDLActivity;
import org.libsdl.app.TouchJoystick;

import java.util.Locale;

/** The game's activity: SDL's, with the touch controls over the picture. */
public class GameActivity extends SDLActivity {
    private TouchControls mControls;
    /** The rate last asked for the window's surface (0: none, or the surface is another one since). */
    private static volatile float sAsked;
    /** When it was asked for (a screen that stays at another rate is asked again), and what the screen said last (for the log). */
    private static long sAskedAt;
    private static volatile String sScreen = "";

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
            mSurface.setOnCapturedPointerListener((v, e) -> mouse() && Desk.captured(e));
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
     * hot the phone is (PowerManager's thermal status; 2 and up: the phone slows itself down), above the 20th how near it will be
     * to that in ten seconds (its thermal headroom, in hundredths; 0 not known) and in the 28th whether it saves its battery.
     * The refresh is the screen's own mode's: Display.getRefreshRate() says the rate this app was given, 60, with the screen at 90.
     * And a surface's rate is a wish that Android weighs with others: the window asks for the screen's mode too.
     */
    public static int screenRate(int limit) {
        final GameActivity a = (GameActivity) getContext();
        final Display d = a == null ? null : a.getDisplay();
        if (d == null) {
            return 0;
        }
        float most = 60.0f;
        final Display.Mode now = d.getMode();
        final StringBuilder rates = new StringBuilder();
        for (Display.Mode m : d.getSupportedModes()) {
            if (m.getPhysicalWidth() == now.getPhysicalWidth() && m.getPhysicalHeight() == now.getPhysicalHeight()) {
                most = Math.max(most, m.getRefreshRate());
                rates.append(' ').append(Math.round(m.getRefreshRate()));
            }
        }
        final float ask = limit <= 0 ? most : Math.min(most, Math.max(60.0f, limit));
        // (the mode for it: that rate, else the slowest one that is a whole number of times it, else the nearest above)
        Display.Mode best = null;
        float bestScore = Float.MAX_VALUE;
        for (Display.Mode m : d.getSupportedModes()) {
            if (m.getPhysicalWidth() != now.getPhysicalWidth() || m.getPhysicalHeight() != now.getPhysicalHeight() || m.getRefreshRate() < ask - 1.0f) {
                continue;
            }
            final float times = m.getRefreshRate() / ask;
            final float score = m.getRefreshRate() + (Math.abs(times - Math.round(times)) < 0.02f ? 0.0f : 1000.0f);
            if (score < bestScore) {
                bestScore = score;
                best = m;
            }
        }
        final int mode = best == null ? 0 : best.getModeId();
        final long time = SystemClock.uptimeMillis();
        if (best != null && Math.abs(now.getRefreshRate() - best.getRefreshRate()) > 1.0f && time - sAskedAt > 10000) {
            sAsked = 0.0f; // (not there after ten seconds: asked again)
        }
        final Surface s = mSurface == null ? null : mSurface.getHolder().getSurface();
        if (s != null && s.isValid() && ask != sAsked) {
            sAskedAt = time;
            a.runOnUiThread(() -> {
                final WindowManager.LayoutParams p = a.getWindow().getAttributes();
                if (p.preferredDisplayModeId != mode) {
                    p.preferredDisplayModeId = mode;
                    a.getWindow().setAttributes(p);
                }
            });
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
        askPhone(a, power, time);
        sScreen = "asked for " + Math.round(ask) + " Hz; the screen's mode " + Math.round(now.getRefreshRate()) + " Hz, the app given "
            + Math.round(d.getRefreshRate()) + "; it can do" + rates;
        return Math.round(now.getRefreshRate()) | (heat & 0xF) << 16 | sHeadroom << 20 | (sSaving ? 1 << 28 : 0);
    }

    private static long sPhoneAt;
    private static int sHeadroom;
    private static boolean sSaving;
    private static volatile String sPhone = "";

    /** The phone's own word on its heat and its battery, every ten seconds (Android answers the headroom no more often than that). */
    private static void askPhone(GameActivity a, PowerManager power, long time) {
        if (power == null || sPhoneAt != 0 && time - sPhoneAt < 10_500) {
            return;
        }
        sPhoneAt = time;
        final float room = power.getThermalHeadroom(10);
        sHeadroom = Float.isNaN(room) || room <= 0.0f ? 0 : Math.min(255, Math.round(room * 100.0f));
        final GameManager games = a.getSystemService(GameManager.class);
        final int mode = games == null ? GameManager.GAME_MODE_UNSUPPORTED : games.getGameMode();
        sSaving = power.isPowerSaveMode() || mode == GameManager.GAME_MODE_BATTERY;
        final StringBuilder s = new StringBuilder("headroom ");
        s.append(sHeadroom == 0 ? "not told" : String.format(Locale.ROOT, "%.2f", sHeadroom / 100.0f));
        final Intent battery = a.registerReceiver(null, new IntentFilter(Intent.ACTION_BATTERY_CHANGED));
        if (battery != null) {
            s.append(String.format(Locale.ROOT, ", battery %.1f C %d%%%s", battery.getIntExtra(BatteryManager.EXTRA_TEMPERATURE, 0) / 10.0f,
                battery.getIntExtra(BatteryManager.EXTRA_LEVEL, 0), battery.getIntExtra(BatteryManager.EXTRA_PLUGGED, 0) != 0 ? " charging" : ""));
        }
        s.append(power.isPowerSaveMode() ? ", battery saver" : "").append(", game mode ").append(mode);
        sPhone = s.toString();
    }

    /** What the phone said of itself the last time it was asked, for the game's log. */
    public static String phoneText() {
        return sPhone;
    }

    /** The keyboard and the mouse connected and how they reach the game, for its log ("" with none). */
    public static String deskText() {
        final SurfaceView picture = mSurface;
        return picture == null ? "" : Desk.text(picture);
    }

    /** What the screen said at the last screenRate, for the game's log. */
    public static String screenText() {
        return sScreen;
    }

    @Override
    protected void onPause() {
        if (mControls != null) {
            mControls.letGo();
            Desk.letGo();
        }
        super.onPause();
    }

    // ---- a real mouse: straight to SDL, past the touch controls (Desk) ----
    private boolean mouse() {
        if (mControls == null || mSurface == null) {
            return false;
        }
        mControls.desk(true);
        return true;
    }

    private boolean pointer(MotionEvent e) {
        if (!Desk.is(e) || !mouse()) {
            return false;
        }
        Desk.hold(mSurface); // (its pointer on the screen though the game took it: asked for again)
        final int[] at = new int[2];
        mSurface.getLocationInWindow(at);
        Desk.pointer(e, at[0], at[1]);
        return true;
    }

    @Override
    public boolean dispatchTouchEvent(MotionEvent e) {
        return pointer(e) || super.dispatchTouchEvent(e);
    }

    @Override
    public boolean dispatchGenericMotionEvent(MotionEvent e) {
        return pointer(e) || super.dispatchGenericMotionEvent(e);
    }

    /** A captured mouse's event that found no view to take it (none had the focus): the game's all the same. */
    @Override
    public boolean dispatchTrackballEvent(MotionEvent e) {
        return e.isFromSource(InputDevice.SOURCE_MOUSE_RELATIVE) && mouse() && Desk.captured(e) || super.dispatchTrackballEvent(e);
    }

    @Override
    public void onPointerCaptureChanged(boolean has) {
        super.onPointerCaptureChanged(has);
        if (mSurface != null) {
            Desk.hold(mSurface);
        }
        if (!has) {
            Desk.letGo(); // (a button held down would never be let go)
        }
    }

    @Override
    public void onWindowFocusChanged(boolean has) {
        super.onWindowFocusChanged(has); // (SDL asks for the mouse again, for a moment too soon on some phones)
        if (has && mSurface != null) {
            mSurface.requestFocus();
            mSurface.postDelayed(() -> Desk.hold(mSurface), 600);
        }
    }

    /** The phone's back button or gesture opens and closes the port's menu (a gamepad's keys go to SDL). */
    @Override
    public boolean dispatchKeyEvent(KeyEvent event) {
        if (event.isFromSource(InputDevice.SOURCE_MOUSE) || event.isFromSource(InputDevice.SOURCE_MOUSE_RELATIVE)) {
            return true; // (a mouse's side buttons, which Android sends as Back and Forward too: the game has them from the mouse)
        }
        if (mControls != null && Desk.is(event)) {
            mControls.desk(true);
        }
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

    // ---- for the new versions (transformers/src/updates.h), the same way ----
    public static String webGet(String address, String accept) {
        return SetupFiles.get(address, accept);
    }

    public static String setupDownload(String address, String file) {
        return SetupFiles.download(address, file);
    }

    /** Android's installer opened on the version downloaded: it asks the player. */
    public static boolean setupInstall() {
        try {
            getContext().startActivity(new Intent(Intent.ACTION_VIEW).setDataAndType(UpdateFile.address(getContext()), UpdateFile.TYPE)
                .addFlags(Intent.FLAG_GRANT_READ_URI_PERMISSION | Intent.FLAG_ACTIVITY_NEW_TASK));
            return true;
        } catch (ActivityNotFoundException | SecurityException x) {
            Log.e("TransformersArmada", "the installer", x);
            return false;
        }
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
