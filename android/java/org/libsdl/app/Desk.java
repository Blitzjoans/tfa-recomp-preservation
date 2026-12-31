package org.libsdl.app;

import android.os.SystemClock;
import android.view.InputDevice;
import android.view.KeyEvent;
import android.view.MotionEvent;
import android.view.View;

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
    private static long sAsked;           // (when the pointer was last asked for again)
    private static int sKeys, sPointer, sCaptured; // (what came of each kind, for the game's log)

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
        if (e.getAction() != KeyEvent.ACTION_DOWN || !is(e.getDeviceId())) {
            return false;
        }
        sKeys++;
        return true;
    }

    /** Whether the game has asked for the mouse (its view turns with it), given by Android or not. */
    public static boolean wanted() {
        return SDLActivity.getMotionListener().inRelativeMode();
    }

    /**
     * The mouse the game has asked for, asked of Android again if it does not have it: Android takes it back by itself (another
     * window for a moment, a device that comes or goes) and says no while the window is not the one in front. What it captures it
     * gives to the view with the focus: the game's picture.
     */
    public static void hold(View picture) {
        if (!wanted()) {
            return;
        }
        if (!picture.isFocused()) {
            picture.requestFocus();
        }
        final long now = SystemClock.uptimeMillis();
        if (!picture.hasPointerCapture() && picture.hasWindowFocus() && now - sAsked > 500) {
            sAsked = now;
            picture.requestPointerCapture();
        }
    }

    /** For the game's log: the keyboards and mice there are, what has come from them, and who has the pointer. */
    public static String text(View picture) {
        final StringBuilder s = new StringBuilder();
        for (int id : InputDevice.getDeviceIds()) {
            final InputDevice d = InputDevice.getDevice(id);
            if (d == null || d.isVirtual() || !d.isExternal()) {
                continue;
            }
            s.append(s.length() == 0 ? "" : ", ").append(String.format("%04x:%04x", d.getVendorId(), d.getProductId()))
                .append(d.supportsSource(InputDevice.SOURCE_MOUSE) ? " mouse" : "")
                .append(d.supportsSource(InputDevice.SOURCE_TOUCHPAD) ? " touchpad" : "")
                .append(d.getKeyboardType() == InputDevice.KEYBOARD_TYPE_ALPHABETIC ? " keyboard" : "")
                .append(TouchJoystick.isGamepad(id) ? " gamepad" : "").append(is(id) ? "" : " (not used as one)");
        }
        if (s.length() == 0) {
            return "";
        }
        return s.append("; keys ").append(sKeys > 0 ? "yes" : "none yet").append(", pointer ").append(sPointer > 0 ? "yes" : "none yet")
            .append(", taken ").append(sCaptured > 0 ? "yes" : "none yet").append("; the game ").append(wanted() ? "wants" : "leaves")
            .append(" the mouse, it ").append(picture.hasPointerCapture() ? "has" : "does not have").append(" it; focus: window ")
            .append(picture.hasWindowFocus() ? "yes" : "no").append(", picture ").append(picture.isFocused() ? "yes" : "no").toString();
    }

    /** A mouse's event (or a touchpad's, which Android turns into one), not a finger's on the screen. */
    public static boolean is(MotionEvent e) {
        return e.isFromSource(InputDevice.SOURCE_MOUSE);
    }

    /** The mouse with its pointer on the screen: `x0`, `y0` is where the game's picture starts in the window. */
    public static void pointer(MotionEvent e, float x0, float y0) {
        sPointer++;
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
        sCaptured++;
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
