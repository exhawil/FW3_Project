package com.fw3.transfer.viewer;

import android.accessibilityservice.AccessibilityService;
import android.accessibilityservice.GestureDescription;
import android.graphics.Path;
import android.os.Build;
import android.os.Handler;
import android.os.Looper;
import android.os.SystemClock;
import android.view.KeyCharacterMap;
import android.view.KeyEvent;
import android.view.accessibility.AccessibilityEvent;

public final class RemoteInput extends AccessibilityService {
    private static volatile RemoteInput active;
    static boolean isConnected() { return active != null; }
    static final java.util.concurrent.atomic.AtomicReference<Runnable> connectionListener =
        new java.util.concurrent.atomic.AtomicReference<>();
    private static void changed() {
        var listener = connectionListener.get();
        if (listener != null) listener.run();
    }
    @Override protected void onServiceConnected() { active = this; changed(); }
    @Override public void onAccessibilityEvent(AccessibilityEvent event) {}
    @Override public void onInterrupt() {}
    @Override public void onDestroy() {
        if (active == this) { active = null; changed(); }
        super.onDestroy();
    }

    static final class Session {
        private static final int MAX_STROKE_POINTS = 256;
        private final Handler main = new Handler(Looper.getMainLooper());
        private volatile boolean open = true;
        private float x, y;
        private boolean inside;
        private final float[] stroke = new float[MAX_STROKE_POINTS * 2];
        private int points;
        private int modifiers;
        private long downAt;

        void accept(byte[] packet, int outputWidth, int outputHeight, int codedWidth, int codedHeight,
                    int screenWidth, int screenHeight) {
            if (!open) return;
            switch (packet[0]) {
                case 4:
                    if (outputWidth <= 0 || outputHeight <= 0 || codedWidth <= 0 || codedHeight <= 0 ||
                            screenWidth <= 0 || screenHeight <= 0) {
                        inside = false;
                        points = 0;
                        break;
                    }
                    // The Windows viewer fits the encoded picture. Android may fit the
                    // display again inside that picture after a rotation or fold.
                    double outer = Math.min(outputWidth / (double)codedWidth, outputHeight / (double)codedHeight);
                    double inner = Math.min(codedWidth / (double)screenWidth, codedHeight / (double)screenHeight);
                    double scale = outer * inner;
                    x = (float)((word(packet, 1) - (outputWidth - screenWidth * scale) / 2) / scale);
                    y = (float)((word(packet, 3) - (outputHeight - screenHeight * scale) / 2) / scale);
                    inside = x >= 0 && y >= 0 && x < screenWidth && y < screenHeight;
                    x = Math.max(0, Math.min(screenWidth - 1, x));
                    y = Math.max(0, Math.min(screenHeight - 1, y));
                    if (points != 0) sampleStroke();
                    break;
                case 5:
                    if (packet[1] == 0) {
                        if (packet[2] != 0 && inside) {
                            points = 0;
                            sampleStroke();
                            downAt = SystemClock.uptimeMillis();
                        } else if (packet[2] == 0 && points != 0) {
                            gesture(strokePath(), Math.max(40, Math.min(1500, SystemClock.uptimeMillis() - downAt)));
                            points = 0;
                        }
                    } else if (packet[2] == 0 && (packet[1] == 1 || packet[1] == 3)) {
                        global(GLOBAL_ACTION_BACK);
                    }
                    break;
                case 6:
                    if (inside && packet[3] == 0 && points == 0) {
                        var scroll = new Path();
                        scroll.moveTo(x, y);
                        int delta = (short)word(packet, 1);
                        scroll.lineTo(x, Math.max(0, Math.min(screenHeight - 1, y + Math.signum(delta) * screenHeight / 4)));
                        gesture(scroll, 160);
                    }
                    break;
                case 7:
                    int scan = Byte.toUnsignedInt(packet[1]);
                    boolean extended = packet[2] != 0, down = packet[3] != 0;
                    if (scan == 1 && !extended) {
                        if (down) global(GLOBAL_ACTION_BACK);
                    } else if (Build.VERSION.SDK_INT >= 33) {
                        int key = androidKey(scan, extended);
                        if (key != KeyEvent.KEYCODE_UNKNOWN) postIfOpen(() -> keyboard(key, down));
                    }
                    break;
                case 8:
                    points = 0;
                    postIfOpen(() -> modifiers = 0);
                    break;
                default: break;
            }
        }

        private static int androidKey(int scan, boolean extended) {
            if (extended) return switch (scan) {
                case 0x1c -> KeyEvent.KEYCODE_NUMPAD_ENTER;
                case 0x1d -> KeyEvent.KEYCODE_CTRL_RIGHT;
                case 0x35 -> KeyEvent.KEYCODE_NUMPAD_DIVIDE;
                case 0x38 -> KeyEvent.KEYCODE_ALT_RIGHT;
                case 0x47 -> KeyEvent.KEYCODE_MOVE_HOME;
                case 0x48 -> KeyEvent.KEYCODE_DPAD_UP;
                case 0x49 -> KeyEvent.KEYCODE_PAGE_UP;
                case 0x4b -> KeyEvent.KEYCODE_DPAD_LEFT;
                case 0x4d -> KeyEvent.KEYCODE_DPAD_RIGHT;
                case 0x4f -> KeyEvent.KEYCODE_MOVE_END;
                case 0x50 -> KeyEvent.KEYCODE_DPAD_DOWN;
                case 0x51 -> KeyEvent.KEYCODE_PAGE_DOWN;
                case 0x52 -> KeyEvent.KEYCODE_INSERT;
                case 0x53 -> KeyEvent.KEYCODE_FORWARD_DEL;
                case 0x5b -> KeyEvent.KEYCODE_META_LEFT;
                case 0x5c -> KeyEvent.KEYCODE_META_RIGHT;
                default -> KeyEvent.KEYCODE_UNKNOWN;
            };
            if (scan >= 0x02 && scan <= 0x0a) return KeyEvent.KEYCODE_1 + scan - 0x02;
            if (scan >= 0x10 && scan <= 0x19) return KeyEvent.KEYCODE_A + "qwertyuiop".charAt(scan - 0x10) - 'a';
            if (scan >= 0x1e && scan <= 0x26) return KeyEvent.KEYCODE_A + "asdfghjkl".charAt(scan - 0x1e) - 'a';
            if (scan >= 0x2c && scan <= 0x32) return KeyEvent.KEYCODE_A + "zxcvbnm".charAt(scan - 0x2c) - 'a';
            return switch (scan) {
                case 0x0b -> KeyEvent.KEYCODE_0;
                case 0x0c -> KeyEvent.KEYCODE_MINUS;
                case 0x0d -> KeyEvent.KEYCODE_EQUALS;
                case 0x0e -> KeyEvent.KEYCODE_DEL;
                case 0x0f -> KeyEvent.KEYCODE_TAB;
                case 0x1a -> KeyEvent.KEYCODE_LEFT_BRACKET;
                case 0x1b -> KeyEvent.KEYCODE_RIGHT_BRACKET;
                case 0x1c -> KeyEvent.KEYCODE_ENTER;
                case 0x1d -> KeyEvent.KEYCODE_CTRL_LEFT;
                case 0x27 -> KeyEvent.KEYCODE_SEMICOLON;
                case 0x28 -> KeyEvent.KEYCODE_APOSTROPHE;
                case 0x29 -> KeyEvent.KEYCODE_GRAVE;
                case 0x2a -> KeyEvent.KEYCODE_SHIFT_LEFT;
                case 0x2b, 0x56 -> KeyEvent.KEYCODE_BACKSLASH;
                case 0x33 -> KeyEvent.KEYCODE_COMMA;
                case 0x34 -> KeyEvent.KEYCODE_PERIOD;
                case 0x35 -> KeyEvent.KEYCODE_SLASH;
                case 0x36 -> KeyEvent.KEYCODE_SHIFT_RIGHT;
                case 0x38 -> KeyEvent.KEYCODE_ALT_LEFT;
                case 0x39 -> KeyEvent.KEYCODE_SPACE;
                case 0x3a -> KeyEvent.KEYCODE_CAPS_LOCK;
                default -> KeyEvent.KEYCODE_UNKNOWN;
            };
        }

        private void keyboard(int key, boolean down) {
            var service = active;
            if (service == null) return;
            int modifier = switch (key) {
                case KeyEvent.KEYCODE_SHIFT_LEFT -> KeyEvent.META_SHIFT_LEFT_ON;
                case KeyEvent.KEYCODE_SHIFT_RIGHT -> KeyEvent.META_SHIFT_RIGHT_ON;
                case KeyEvent.KEYCODE_ALT_LEFT -> KeyEvent.META_ALT_LEFT_ON;
                case KeyEvent.KEYCODE_ALT_RIGHT -> KeyEvent.META_ALT_RIGHT_ON;
                case KeyEvent.KEYCODE_CTRL_LEFT -> KeyEvent.META_CTRL_LEFT_ON;
                case KeyEvent.KEYCODE_CTRL_RIGHT -> KeyEvent.META_CTRL_RIGHT_ON;
                case KeyEvent.KEYCODE_META_LEFT -> KeyEvent.META_META_LEFT_ON;
                case KeyEvent.KEYCODE_META_RIGHT -> KeyEvent.META_META_RIGHT_ON;
                default -> 0;
            };
            if (modifier != 0) {
                if (down) modifiers |= modifier;
                else modifiers &= ~modifier;
                return;
            }
            if (key == KeyEvent.KEYCODE_CAPS_LOCK) {
                if (down) modifiers ^= KeyEvent.META_CAPS_LOCK_ON;
                return;
            }
            var ime = service.getInputMethod();
            var connection = ime == null ? null : ime.getCurrentInputConnection();
            if (connection == null) return;
            int meta = KeyEvent.normalizeMetaState(modifiers);
            int action = down ? KeyEvent.ACTION_DOWN : KeyEvent.ACTION_UP;
            long now = SystemClock.uptimeMillis();
            var event = new KeyEvent(now, now, action, key, 0, meta, KeyCharacterMap.VIRTUAL_KEYBOARD, 0,
                KeyEvent.FLAG_SOFT_KEYBOARD);
            int character = event.getUnicodeChar();
            if (key != KeyEvent.KEYCODE_ENTER && key != KeyEvent.KEYCODE_TAB &&
                    (meta & (KeyEvent.META_CTRL_ON | KeyEvent.META_ALT_ON | KeyEvent.META_META_ON)) == 0 &&
                    Character.isValidCodePoint(character) && character >= ' ' && !Character.isISOControl(character)) {
                if (down) connection.commitText(new String(Character.toChars(character)), 1, null);
            } else connection.sendKeyEvent(event);
        }

        private static int word(byte[] packet, int offset) {
            return Byte.toUnsignedInt(packet[offset]) | Byte.toUnsignedInt(packet[offset + 1]) << 8;
        }

        private void sampleStroke() {
            if (points != 0 && stroke[2 * points - 2] == x && stroke[2 * points - 1] == y) return;
            if (points == MAX_STROKE_POINTS) {
                // Keep the start and thin older points while retaining space for the latest motion.
                for (int i = 1; i < points / 2; ++i) {
                    stroke[2 * i] = stroke[4 * i];
                    stroke[2 * i + 1] = stroke[4 * i + 1];
                }
                points /= 2;
            }
            stroke[2 * points] = x;
            stroke[2 * points + 1] = y;
            ++points;
        }

        private Path strokePath() {
            var path = new Path();
            path.moveTo(stroke[0], stroke[1]);
            for (int i = 1; i < points; ++i) path.lineTo(stroke[2 * i], stroke[2 * i + 1]);
            return path;
        }

        private void gesture(Path path, long millis) {
            postIfOpen(() -> {
                var input = active;
                if (!open || input == null) return;
                var gesture = new GestureDescription.Builder()
                    .addStroke(new GestureDescription.StrokeDescription(path, 0, millis)).build();
                input.dispatchGesture(gesture, null, null);
            });
        }

        private void global(int action) {
            postIfOpen(() -> {
                var input = active;
                if (open && input != null) input.performGlobalAction(action);
            });
        }

        private synchronized void postIfOpen(Runnable action) {
            if (open) main.postAtTime(action, this, SystemClock.uptimeMillis());
        }

        synchronized void close() {
            if (!open) return;
            open = false;
            main.removeCallbacksAndMessages(this);
        }
    }
}
