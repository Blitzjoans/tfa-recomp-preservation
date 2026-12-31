package org.tfarmada.recomp;

import android.content.Context;
import android.graphics.Canvas;
import android.graphics.Paint;
import android.graphics.Path;
import android.hardware.input.InputManager;
import android.view.InputDevice;
import android.view.KeyEvent;
import android.view.MotionEvent;
import android.view.View;

import org.libsdl.app.Desk;
import org.libsdl.app.TouchJoystick;

import java.util.ArrayList;
import java.util.List;

/**
 * The on-screen controls: a DualShock 2's, as a gamepad of SDL's (TouchJoystick). The left stick comes under the thumb
 * anywhere in the lower left; a drag in the free part of the right half is the right stick (the view). Hidden while a real
 * gamepad is connected, and while the player has a keyboard or a mouse: the game is then the PC's. A finger on the screen
 * brings them back, until a key or the mouse is used again. While the port's menu (F1) is open only the button that closes it
 * is left, and every other touch goes to the menu as a mouse.
 */
public class TouchControls extends View implements InputManager.InputDeviceListener {
    private static final int CROSS = 0, CIRCLE = 1, SQUARE = 2, TRIANGLE = 3, TEXT = 4, ARROW = 5, MENU = 6;

    private static class Control {
        int shape, key, axis = -1; // (key: a KeyEvent's; axis 4 / 5: L2 / R2)
        String text = "";
        float x, y, r;
        float wide = 1.0f; // (a pill: its half width in radii)
        int angle;         // (an arrow's)
        int pointer = -1;
        boolean toggle;    // (L3 and R3: held until touched again)
        boolean held;
    }

    private static class Stick {
        int axis;
        float restX, restY, x, y, r, dx, dy;
        int pointer = -1;
        boolean shown;
    }

    private final List<Control> mControls = new ArrayList<Control>();
    private final Stick mLeft = new Stick(), mRight = new Stick();
    private final Paint mFill = new Paint(Paint.ANTI_ALIAS_FLAG), mLine = new Paint(Paint.ANTI_ALIAS_FLAG), mText = new Paint(Paint.ANTI_ALIAS_FLAG);
    private final InputManager mInput;
    private final Control mMenu;
    private boolean mPad, mReady, mMenuOpen, mSetup, mTapR3; // (mTapR3: R3 is the zoom's, a tap in and a tap out)
    private boolean mDeskThere, mDesk; // (a keyboard or a mouse connected; the player's now)

    public TouchControls(Context context) {
        super(context);
        mLine.setStyle(Paint.Style.STROKE);
        mText.setTextAlign(Paint.Align.CENTER);
        mText.setFakeBoldText(true);
        mLeft.axis = 0;
        mRight.axis = 2;
        mLeft.shown = true;
        control(CROSS, KeyEvent.KEYCODE_BUTTON_A, "");
        control(CIRCLE, KeyEvent.KEYCODE_BUTTON_B, "");
        control(SQUARE, KeyEvent.KEYCODE_BUTTON_X, "");
        control(TRIANGLE, KeyEvent.KEYCODE_BUTTON_Y, "");
        control(TEXT, KeyEvent.KEYCODE_BUTTON_L1, "L1").wide = 1.5f;
        control(TEXT, KeyEvent.KEYCODE_BUTTON_R1, "R1").wide = 1.5f;
        Control l2 = control(TEXT, 0, "L2"), r2 = control(TEXT, 0, "R2");
        l2.axis = 4;
        r2.axis = 5;
        l2.wide = r2.wide = 1.5f;
        control(TEXT, KeyEvent.KEYCODE_BUTTON_THUMBL, "L3").toggle = true;
        control(TEXT, KeyEvent.KEYCODE_BUTTON_THUMBR, "R3").toggle = true;
        control(TEXT, KeyEvent.KEYCODE_BUTTON_SELECT, "SELECT").wide = 1.9f;
        control(TEXT, KeyEvent.KEYCODE_BUTTON_START, "START").wide = 1.9f;
        int[] keys = { KeyEvent.KEYCODE_DPAD_UP, KeyEvent.KEYCODE_DPAD_RIGHT, KeyEvent.KEYCODE_DPAD_DOWN, KeyEvent.KEYCODE_DPAD_LEFT };
        for (int i = 0; i < 4; i++) {
            control(ARROW, keys[i], "").angle = 90 * i;
        }
        mMenu = control(MENU, 0, "");
        mInput = (InputManager) context.getSystemService(Context.INPUT_SERVICE);
    }

    private Control control(int shape, int key, String text) {
        Control c = new Control();
        c.shape = shape;
        c.key = key;
        c.text = text;
        mControls.add(c);
        return c;
    }

    // ---- where they are: in units of the screen's height, held to a size a thumb likes on both of a foldable's screens
    @Override
    protected void onSizeChanged(int w, int h, int oldW, int oldH) {
        super.onSizeChanged(w, h, oldW, oldH);
        letGo();
        float dp = getResources().getDisplayMetrics().density;
        float u = Math.min(h, 420.0f * dp) / 100.0f; // (a hundredth of the controls' height)
        float edge = 5.0f * u, r = 7.0f * u;
        float right = w - edge, bottom = h - edge;
        // the face buttons, lower right
        float fx = right - 19.0f * u, fy = bottom - 21.0f * u, d = 12.5f * u;
        place(0, fx, fy + d, r);
        place(1, fx + d, fy, r);
        place(2, fx - d, fy, r);
        place(3, fx, fy - d, r);
        // the shoulders: above the thumbs' places
        float sy = Math.min(h - 88.0f * u, h * 0.5f) + 7.0f * u;
        sy = Math.max(sy, 11.0f * u);
        place(6, edge + 9.0f * u, sy, 6.0f * u);
        place(4, edge + 29.0f * u, sy, 6.0f * u);
        place(7, right - 9.0f * u, sy, 6.0f * u);
        place(5, right - 29.0f * u, sy, 6.0f * u);
        // L3 and R3, select and start, the menu
        place(8, edge + 48.0f * u, bottom - 6.0f * u, 5.0f * u);
        place(9, right - 45.0f * u, bottom - 6.0f * u, 5.0f * u);
        place(10, w * 0.5f - 11.0f * u, 6.5f * u, 4.2f * u);
        place(11, w * 0.5f + 11.0f * u, 6.5f * u, 4.2f * u);
        // the d-pad over the left stick's place
        float px = edge + 14.0f * u, py = bottom - 53.0f * u, pd = 8.6f * u;
        place(12, px, py - pd, 5.2f * u);
        place(13, px + pd, py, 5.2f * u);
        place(14, px, py + pd, 5.2f * u);
        place(15, px - pd, py, 5.2f * u);
        mMenu.x = w * 0.5f + 30.0f * u;
        mMenu.y = 6.5f * u;
        mMenu.r = 4.2f * u;
        mLeft.r = mRight.r = 13.0f * u;
        mLeft.restX = edge + 20.0f * u;
        mLeft.restY = bottom - 19.0f * u;
        mText.setTextSize(4.4f * u);
        mLine.setStrokeWidth(0.7f * u);
        invalidate();
    }

    private void place(int i, float x, float y, float r) {
        Control c = mControls.get(i);
        c.x = x;
        c.y = y;
        c.r = r;
    }

    // ---- what is shown: looked at a few times a second (the menu opens by a key, a pad or a touch) ----
    private final Runnable mLook = new Runnable() {
        @Override
        public void run() {
            int state = GameActivity.nativeState();
            boolean ready = (state & 1) != 0, menu = (state & 2) != 0, setup = (state & 4) != 0;
            mTapR3 = (state & 8) != 0;
            if (ready != mReady || menu != mMenuOpen || setup != mSetup) {
                mReady = ready;
                mSetup = setup;
                mMenuOpen = menu;
                letGo();
                pads();
                invalidate();
            }
            postDelayed(this, 100);
        }
    };

    @Override
    protected void onAttachedToWindow() {
        super.onAttachedToWindow();
        mInput.registerInputDeviceListener(this, null);
        post(mLook);
    }

    @Override
    protected void onDetachedFromWindow() {
        removeCallbacks(mLook);
        mInput.unregisterInputDeviceListener(this);
        super.onDetachedFromWindow();
    }

    @Override public void onInputDeviceAdded(int id) { pads(); }
    @Override public void onInputDeviceRemoved(int id) { pads(); }
    @Override public void onInputDeviceChanged(int id) { pads(); }

    // (one pad at a time: the touch controls' goes when a real one comes, so that the game's first player is that one; with a
    // keyboard or a mouse too, as on a PC with no pad)
    private void pads() {
        boolean pad = false, desk = false;
        for (int id : InputDevice.getDeviceIds()) {
            pad = pad || TouchJoystick.isGamepad(id);
            desk = desk || Desk.is(id);
        }
        if (desk != mDeskThere) {
            mDeskThere = desk;
            mDesk = desk;
            if (!desk) {
                Desk.letGo();
            }
        }
        if (pad != mPad) {
            letGo();
        }
        mPad = pad;
        if (away()) {
            letGo();
            TouchJoystick.remove();
        } else if (mReady) {
            TouchJoystick.add();
        }
        invalidate();
    }

    private boolean away() {
        return mPad || mDesk;
    }

    /** A key or the mouse used, or a finger on the screen instead. */
    public void desk(boolean used) {
        if (used != mDesk) {
            mDesk = used;
            pads();
        }
    }

    // ---- touches ----
    public void letGo() {
        for (Control c : mControls) {
            c.pointer = -1;
            press(c, false);
        }
        release(mLeft);
        release(mRight);
        invalidate();
    }

    private void press(Control c, boolean down) {
        if (c.held == down) {
            return;
        }
        c.held = down;
        if (c == mMenu) {
            return;
        }
        if (c.axis >= 0) {
            TouchJoystick.axis(c.axis, down ? 1.0f : 0.0f);
        } else {
            TouchJoystick.button(c.key, down);
        }
        if (down) {
            performHapticFeedback(android.view.HapticFeedbackConstants.KEYBOARD_TAP);
        }
    }

    private void release(Stick s) {
        s.pointer = -1;
        s.dx = s.dy = 0.0f;
        TouchJoystick.axis(s.axis, 0.0f);
        TouchJoystick.axis(s.axis + 1, 0.0f);
    }

    private void move(Stick s, float x, float y) {
        float dx = (x - s.x) / s.r, dy = (y - s.y) / s.r;
        float far = (float) Math.sqrt(dx * dx + dy * dy);
        if (far > 1.0f) {
            // (past its ring the stick comes along: turning back answers at once)
            s.x = x - dx / far * s.r;
            s.y = y - dy / far * s.r;
            dx /= far;
            dy /= far;
        }
        s.dx = dx;
        s.dy = dy;
        TouchJoystick.axis(s.axis, dx);
        TouchJoystick.axis(s.axis + 1, dy);
    }

    private Control at(float x, float y, float slack) {
        Control best = null;
        float least = 1.0f;
        for (Control c : mControls) {
            if (mMenuOpen && (mSetup || c != mMenu)) {
                continue;
            }
            float dx = Math.max(0.0f, Math.abs(x - c.x) - c.r * (c.wide - 1.0f)), dy = y - c.y;
            float far = (float) Math.sqrt(dx * dx + dy * dy) / (c.r * slack);
            if (far < least) {
                least = far;
                best = c;
            }
        }
        return best;
    }

    private boolean faceOrArrow(Control c) {
        return c != null && (c.shape <= TRIANGLE || c.shape == ARROW);
    }

    private boolean down(int id, float x, float y) {
        Control c = at(x, y, 1.3f);
        if (c != null) {
            if (c == mMenu) {
                TouchJoystick.menuKey();
                return true;
            }
            if (c.toggle && !c.held && mTapR3 && c.key == KeyEvent.KEYCODE_BUTTON_THUMBR) {
                c.pointer = id;
                press(c, true);
            } else if (c.toggle) {
                press(c, !c.held);
            } else {
                c.pointer = id;
                press(c, true);
            }
            return true;
        }
        if (mMenuOpen) {
            return false; // (the menu's: SDL's surface below gets the touch)
        }
        Stick s = x < getWidth() * 0.42f ? mLeft : mRight;
        if (s.pointer < 0) {
            s.pointer = id;
            s.x = x;
            s.y = y;
            if (s == mLeft && Math.hypot(x - s.restX, y - s.restY) < s.r) {
                s.x = s.restX; // (on the ring drawn: pushed from its middle at once)
                s.y = s.restY;
            }
            move(s, x, y);
        }
        return true;
    }

    @Override
    public boolean onTouchEvent(MotionEvent e) {
        if (mReady && mDesk && !mPad && e.getActionMasked() == MotionEvent.ACTION_DOWN) {
            desk(false);
            if (!mMenuOpen) {
                return true; // (this touch only brings the controls back)
            }
        }
        if (!mReady || (mPad && !mMenuOpen)) {
            // (a real pad: a touch at the top opens the menu all the same)
            return mReady && e.getActionMasked() == MotionEvent.ACTION_DOWN && menuTouch(e);
        }
        int i = e.getActionIndex(), id = e.getPointerId(i);
        boolean mine = true;
        switch (e.getActionMasked()) {
        case MotionEvent.ACTION_DOWN:
        case MotionEvent.ACTION_POINTER_DOWN:
            mine = down(id, e.getX(i), e.getY(i));
            break;
        case MotionEvent.ACTION_MOVE:
            for (int p = 0; p < e.getPointerCount(); p++) {
                int which = e.getPointerId(p);
                float x = e.getX(p), y = e.getY(p);
                if (which == mLeft.pointer) {
                    move(mLeft, x, y);
                } else if (which == mRight.pointer) {
                    move(mRight, x, y);
                } else {
                    // a thumb sliding from one face button (or arrow) to the next presses that one
                    for (Control c : mControls) {
                        if (c.pointer == which && faceOrArrow(c)) {
                            Control to = at(x, y, 1.0f);
                            if (to != c && faceOrArrow(to) && to.pointer < 0) {
                                c.pointer = -1;
                                press(c, false);
                                to.pointer = which;
                                press(to, true);
                            }
                            break;
                        }
                    }
                }
            }
            break;
        case MotionEvent.ACTION_UP:
        case MotionEvent.ACTION_POINTER_UP:
            if (id == mLeft.pointer) {
                release(mLeft);
            }
            if (id == mRight.pointer) {
                release(mRight);
            }
            for (Control c : mControls) {
                if (c.pointer == id) {
                    c.pointer = -1;
                    press(c, false);
                }
            }
            break;
        case MotionEvent.ACTION_CANCEL:
            letGo();
            break;
        default:
            break;
        }
        invalidate();
        return mine;
    }

    private boolean menuTouch(MotionEvent e) {
        if (Math.hypot(e.getX() - mMenu.x, e.getY() - mMenu.y) > mMenu.r * 2.0f) {
            return false;
        }
        TouchJoystick.menuKey();
        return true;
    }

    // ---- drawn ----
    @Override
    protected void onDraw(Canvas canvas) {
        if (!mReady || (mPad && !mMenuOpen) || (mDesk && !mPad)) {
            return;
        }
        if (!mMenuOpen) {
            stick(canvas, mLeft);
            if (mRight.pointer >= 0) {
                stick(canvas, mRight);
            }
        }
        for (Control c : mControls) {
            if (!mMenuOpen || (c == mMenu && !mSetup)) {
                draw(canvas, c);
            }
        }
    }

    private void stick(Canvas canvas, Stick s) {
        float x = s.pointer >= 0 ? s.x : s.restX, y = s.pointer >= 0 ? s.y : s.restY;
        mLine.setColor(0x50FFFFFF);
        mFill.setColor(0x18FFFFFF);
        canvas.drawCircle(x, y, s.r, mFill);
        canvas.drawCircle(x, y, s.r, mLine);
        mFill.setColor(s.pointer >= 0 ? 0x90FFFFFF : 0x48FFFFFF);
        canvas.drawCircle(x + s.dx * s.r, y + s.dy * s.r, s.r * 0.42f, mFill);
    }

    private void draw(Canvas canvas, Control c) {
        float half = c.r * c.wide;
        mFill.setColor(c.held ? 0x80FFFFFF : 0x28101820);
        mLine.setColor(0x60FFFFFF);
        canvas.drawRoundRect(c.x - half, c.y - c.r, c.x + half, c.y + c.r, c.r, c.r, mFill);
        canvas.drawRoundRect(c.x - half, c.y - c.r, c.x + half, c.y + c.r, c.r, c.r, mLine);
        float s = c.r * 0.42f;
        switch (c.shape) {
        case CROSS:
            mLine.setColor(0xD07FB2F0);
            canvas.drawLine(c.x - s, c.y - s, c.x + s, c.y + s, mLine);
            canvas.drawLine(c.x - s, c.y + s, c.x + s, c.y - s, mLine);
            break;
        case CIRCLE:
            mLine.setColor(0xD0F07F7F);
            canvas.drawCircle(c.x, c.y, s * 1.1f, mLine);
            break;
        case SQUARE:
            mLine.setColor(0xD0E8A0D8);
            canvas.drawRect(c.x - s, c.y - s, c.x + s, c.y + s, mLine);
            break;
        case TRIANGLE:
            mLine.setColor(0xD080E0B0);
            canvas.drawPath(triangle(c.x, c.y - s * 0.15f, s * 1.25f, 0), mLine);
            break;
        case ARROW:
            mFill.setColor(0xB0FFFFFF);
            canvas.drawPath(triangle(c.x, c.y, s, c.angle), mFill);
            break;
        case MENU:
            mLine.setColor(0xC0FFFFFF);
            for (int i = -1; i <= 1; i++) {
                canvas.drawLine(c.x - s, c.y + i * s * 0.8f, c.x + s, c.y + i * s * 0.8f, mLine);
            }
            break;
        default:
            mText.setColor(0xC0FFFFFF);
            canvas.drawText(c.text, c.x, c.y - (mText.ascent() + mText.descent()) * 0.5f, mText);
            break;
        }
    }

    private Path triangle(float x, float y, float s, int angle) {
        Path p = new Path();
        for (int i = 0; i < 3; i++) {
            double a = Math.toRadians(angle - 90 + 120 * i);
            float px = x + (float) Math.cos(a) * s, py = y + (float) Math.sin(a) * s;
            if (i == 0) {
                p.moveTo(px, py);
            } else {
                p.lineTo(px, py);
            }
        }
        p.close();
        return p;
    }
}
