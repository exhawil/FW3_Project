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
        private final Handler main = new Handler(Looper.getMainLooper());
        private volatile boolean open = true;
        private float x, y;
        private boolean inside;
        private Path stroke;
        private long downAt;

        void accept(byte[] packet, int outputWidth, int outputHeight, int codedWidth, int codedHeight,
                    int screenWidth, int screenHeight) {
            switch (packet[0]) {
                case 4:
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
                    if (stroke != null) stroke.lineTo(x, y);
                    break;
                case 5:
                    if (packet[1] == 0) {
                        if (packet[2] != 0 && inside) {
                            stroke = new Path();
                            stroke.moveTo(x, y);
                            downAt = SystemClock.uptimeMillis();
                        } else if (packet[2] == 0 && stroke != null) {
                            gesture(stroke, Math.max(40, Math.min(1500, SystemClock.uptimeMillis() - downAt)));
                            stroke = null;
                        }
                    } else if (packet[2] == 0 && (packet[1] == 1 || packet[1] == 3)) {
                        global(GLOBAL_ACTION_BACK);
                    }
                    break;
                case 6:
                    if (inside && packet[3] == 0 && stroke == null) {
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
                case 8: stroke = null; break;
                default: break;
            }
        }

        private static int word(byte[] packet, int offset) {
            return Byte.toUnsignedInt(packet[offset]) | Byte.toUnsignedInt(packet[offset + 1]) << 8;
        }

        private void gesture(Path path, long millis) {
            main.post(() -> {
                var input = active;
                if (!open || input == null) return;
                var gesture = new GestureDescription.Builder()
                    .addStroke(new GestureDescription.StrokeDescription(path, 0, millis)).build();
                input.dispatchGesture(gesture, null, null);
            });
        }

        private void global(int action) {
            main.post(() -> {
                var input = active;
                if (open && input != null) input.performGlobalAction(action);
            });
        }

        void close() { open = false; }
    }
}
