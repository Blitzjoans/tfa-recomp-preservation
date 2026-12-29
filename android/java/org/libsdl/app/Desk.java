package org.libsdl.app;

import android.view.InputDevice;
import android.view.KeyEvent;
import android.view.MotionEvent;

/**
 * A real keyboard and mouse: which of Android's devices are one, and the mouse's movement, buttons and wheel for SDL, so that
 * the game has them as on a PC. SDL's own listener leaves out what a captured pointer sends (Android gives it as ACTION_MOVE, and
 * its buttons as ACTION_BUTTON_PRESS), and of several movements that come in one event it takes the last. SDL's natives are this
 * package's (SDLActivity), so this class is too.
 */
public class Desk {
    private static int sButtons;          // (MotionEvent's bits, as SDL was last told)
    private static int sPad = -1;         // (a captured touchpad: the finger followed, and where it was)
    private static float sPadX, sPadY;

    /** A keyboard with letters, or a mouse or touchpad, that the player connected: not the phone's own keys, nor a gamepad's extras. */
    public static boolean is(int deviceId) {
        InputDevice d = InputDevice.getDevice(deviceId);
        if (d == null || d.isVirtual() || !d.isExternal() || ofGamepad(d)) {
            return false;
        }
        return d.supportsSource(InputDevice.SOURCE_MOUSE) || d.supportsSource(InputDevice.SOURCE_TOUCHPAD)
            || d.getKeyboardType() == InputDevice.KEYBOARD_TYPE_ALPHABETIC;
    }

    // (some pads come with a keyboard or a mouse beside them: a DualSense's touchpad, a phone pad's extra keys)
    private static boolean ofGamepad(InputDevice d) {
        for (int id : InputDevice.getDeviceIds()) {
            InputDevice o = InputDevice.getDevice(id);
            if (TouchJoystick.isGamepad(id) && o != null && (id == d.getId()
                || o.getVendorId() != 0 && o.getVendorId() == d.getVendorId() && o.getProductId() == d.getProductId())) {
                return true;
            }
        }
        return false;
    }

    /** A key of such a keyboard. */
    public static boolean is(KeyEvent e) {
        return e.getAction() == KeyEvent.ACTION_DOWN && is(e.getDeviceId());
    }

    /** A mouse's event (or a touchpad's, which Android turns into one), not a finger's on the screen. */
    public static boolean is(MotionEvent e) {
        return e.isFromSource(InputDevice.SOURCE_MOUSE);
    }

    /** The mouse with its pointer on the screen: `x0`, `y0` is where the game's picture starts in the window. */
    public static void pointer(MotionEvent e, float x0, float y0) {
        final float x = e.getX() - x0, y = e.getY() - y0;
        switch (e.getActionMasked()) {
        case MotionEvent.ACTION_HOVER_MOVE:
        case MotionEvent.ACTION_MOVE:
            SDLActivity.onNativeMouse(0, MotionEvent.ACTION_HOVER_MOVE, x, y, false);
            break;
        case MotionEvent.ACTION_DOWN:
        case MotionEvent.ACTION_UP:
        case MotionEvent.ACTION_BUTTON_PRESS:
        case MotionEvent.ACTION_BUTTON_RELEASE:
            buttons(e.getButtonState(), x, y, false);
            break;
        case MotionEvent.ACTION_CANCEL:
            buttons(0, x, y, false);
            break;
        case MotionEvent.ACTION_SCROLL:
            wheel(e);
            break;
        default:
            break;
        }
    }

    /** The mouse taken by the game (the pointer captured): its events say how far it moved. */
    public static boolean captured(MotionEvent e) {
        final int action = e.getActionMasked();
        if (action == MotionEvent.ACTION_SCROLL) {
            wheel(e);
            return true;
        }
        final boolean press = action == MotionEvent.ACTION_BUTTON_PRESS || action == MotionEvent.ACTION_BUTTON_RELEASE;
        if (!press) { // (a button's own event repeats the movement of the one it comes with)
            if (e.isFromSource(InputDevice.SOURCE_TOUCHPAD)) {
                touchpad(e, action);
            } else {
                float dx = e.getX(), dy = e.getY();
                for (int i = 0; i < e.getHistorySize(); i++) {
                    dx += e.getHistoricalX(i);
                    dy += e.getHistoricalY(i);
                }
                moved(dx, dy);
            }
        }
        buttons(action == MotionEvent.ACTION_CANCEL ? 0 : e.getButtonState(), 0.0f, 0.0f, true);
        return true;
    }

    /** The mouse gone, or the game left: no button stays down. */
    public static void letGo() {
        buttons(0, 0.0f, 0.0f, true);
        sPad = -1;
    }

    // A captured touchpad says where the fingers are on it, in its own units: the first one moves the view, the pad's width as the screen's.
    private static void touchpad(MotionEvent e, int action) {
        final int at = sPad < 0 ? -1 : e.findPointerIndex(sPad);
        final boolean up = action == MotionEvent.ACTION_UP || action == MotionEvent.ACTION_CANCEL
            || action == MotionEvent.ACTION_POINTER_UP && e.getActionIndex() == at;
        if (at >= 0 && !up) {
            final InputDevice d = e.getDevice();
            final InputDevice.MotionRange wide = d == null ? null : d.getMotionRange(MotionEvent.AXIS_X, InputDevice.SOURCE_TOUCHPAD);
            final float scale = wide == null || wide.getRange() <= 0.0f ? 1.0f : 1600.0f / wide.getRange();
            moved((e.getX(at) - sPadX) * scale, (e.getY(at) - sPadY) * scale);
        }
        if (up) {
            sPad = -1;
            return;
        }
        final int now = at >= 0 ? at : 0;
        sPad = e.getPointerId(now);
        sPadX = e.getX(now);
        sPadY = e.getY(now);
    }

    private static void moved(float dx, float dy) {
        if (dx != 0.0f || dy != 0.0f) {
            SDLActivity.onNativeMouse(0, MotionEvent.ACTION_MOVE, dx, dy, true);
        }
    }

    private static void wheel(MotionEvent e) {
        SDLActivity.onNativeMouse(0, MotionEvent.ACTION_SCROLL, e.getAxisValue(MotionEvent.AXIS_HSCROLL), e.getAxisValue(MotionEvent.AXIS_VSCROLL), false);
    }

    // Each button that changed, one by one (SDL hears of one at a time).
    private static void buttons(int now, float x, float y, boolean relative) {
        for (int b = MotionEvent.BUTTON_PRIMARY; b <= MotionEvent.BUTTON_FORWARD; b <<= 1) {
            if (((now ^ sButtons) & b) != 0) {
                sButtons ^= b;
                SDLActivity.onNativeMouse(sides(sButtons), (now & b) != 0 ? MotionEvent.ACTION_DOWN : MotionEvent.ACTION_UP, x, y, relative);
            }
        }
    }

    // (the two side buttons: SDL's Android side has them the other way round from a PC's)
    private static int sides(int buttons) {
        final int back = MotionEvent.BUTTON_BACK, forward = MotionEvent.BUTTON_FORWARD;
        return buttons & ~(back | forward) | ((buttons & back) != 0 ? forward : 0) | ((buttons & forward) != 0 ? back : 0);
    }
}
