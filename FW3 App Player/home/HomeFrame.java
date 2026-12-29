package com.fw3.home;

import android.app.NativeActivity;
import android.view.View;

final class HomeFrame {
    static { System.loadLibrary("home"); }
    private static native void refreshCatalog(NativeActivity activity);
    private static int request;

    static void schedule(NativeActivity activity, View content) {
        final int current = ++request;
        content.post(() -> {
            if (current != request || activity.isFinishing() || activity.isDestroyed()) return;
            Runnable refresh = () -> {
                if (current == request && !activity.isFinishing() && !activity.isDestroyed()) {
                    refreshCatalog(activity);
                }
            };
            if (content.isHardwareAccelerated() && content.getViewTreeObserver().isAlive()) {
                content.getViewTreeObserver().registerFrameCommitCallback(() -> content.post(refresh));
                content.invalidate();
            } else {
                content.postOnAnimation(() -> content.postOnAnimation(refresh));
            }
        });
    }

    static void cancel() {
        ++request;
    }
}
