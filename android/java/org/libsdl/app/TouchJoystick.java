package org.libsdl.app;

import android.os.Handler;
import android.os.Looper;
import android.view.KeyEvent;

/**
 * The on-screen controls as a gamepad of SDL's own: its natives are this package's (SDLControllerManager), so this class is
 * too. The game then sees it as any other pad.
 */
public class TouchJoystick {
    private static final int ID = 0x7FA0; // (no input device of Android's has it)
    private static final int AXES = 6;    // left X Y, right X Y, L2, R2
    private static final float[] mLast = new float[AXES];
    private static boolean mAdded = false;

    public static void add() {
        if (mAdded) {
            return;
        }
        mAdded = true;
        // SDL_GamepadButton's bits 0..14 (A B X Y back guide start, the sticks, L1 R1, the d-pad); the six axes' bits
        SDLControllerManager.nativeAddJoystick(ID, "Touch controls", "tfarmada-touch", 0, 0, 0x7FFF, AXES, 0x3F, 0,
            false, false, false, false);
    }

    public static void remove() {
        if (!mAdded) {
            return;
        }
        for (int i = 0; i < AXES; i++) {
            axis(i, 0.0f);
        }
        mAdded = false;
        SDLControllerManager.nativeRemoveJoystick(ID);
    }

    public static boolean added() {
        return mAdded;
    }

    public static void button(int keycode, boolean down) {
        if (!mAdded) {
            return;
        }
        if (down) {
            SDLControllerManager.onNativePadDown(ID, keycode, 0);
        } else {
            SDLControllerManager.onNativePadUp(ID, keycode, 0);
        }
    }

    public static void axis(int axis, float value) {
        if (!mAdded || mLast[axis] == value) {
            return;
        }
        if (mLast[axis] == 0.0f) {
            SDLControllerManager.onNativeJoy(ID, axis, 0.0f); // (SDL takes an axis' first value as its rest)
        }
        mLast[axis] = value;
        SDLControllerManager.onNativeJoy(ID, axis, value);
    }

    /** F1, as a keyboard would press it (for a moment: the game looks at its keys once a picture): the port's menu. */
    public static void menuKey() {
        SDLActivity.onNativeKeyDown(KeyEvent.KEYCODE_F1);
        new Handler(Looper.getMainLooper()).postDelayed(new Runnable() {
            @Override
            public void run() {
                SDLActivity.onNativeKeyUp(KeyEvent.KEYCODE_F1);
            }
        }, 80);
    }

    /** A real gamepad among Android's input devices. */
    public static boolean isGamepad(int deviceId) {
        android.view.InputDevice d = android.view.InputDevice.getDevice(deviceId);
        return d != null && !d.isVirtual()
            && (d.getSources() & android.view.InputDevice.SOURCE_GAMEPAD) == android.view.InputDevice.SOURCE_GAMEPAD
            && (d.getSources() & android.view.InputDevice.SOURCE_JOYSTICK) == android.view.InputDevice.SOURCE_JOYSTICK;
    }
}
