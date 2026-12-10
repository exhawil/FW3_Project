package com.fw3.transfer.viewer;

import android.accessibilityservice.AccessibilityService;
import android.accessibilityservice.GestureDescription;
import android.graphics.Path;
import android.os.Handler;
import android.os.Looper;
import android.os.SystemClock;
import android.view.accessibility.AccessibilityEvent;

public final class RemoteInput extends AccessibilityService {
    private static volatile RemoteInput active;
    @Override protected void onServiceConnected() { active = this; }
    @Override public void onAccessibilityEvent(AccessibilityEvent event) {}
    @Override public void onInterrupt() {}
    @Override public void onDestroy() {
        if (active == this) active = null;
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
                    if (packet[1] == 1 && packet[3] != 0) global(GLOBAL_ACTION_BACK);
                    break;
                case 8: points = 0; break;
                default: break;
            }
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
