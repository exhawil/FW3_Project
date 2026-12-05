package com.fw3.transfer.viewer;

import android.content.Context;
import android.graphics.Canvas;
import android.graphics.Paint;
import android.graphics.Typeface;
import android.os.Bundle;
import android.view.HapticFeedbackConstants;
import android.view.KeyEvent;
import android.view.MotionEvent;
import android.view.View;
import android.view.accessibility.AccessibilityNodeInfo;
import java.util.function.IntConsumer;

final class VolumeJog extends View {
    private static final int UP = 6, DOWN = 4;
    private final Paint paint = new Paint(Paint.ANTI_ALIAS_FLAG);
    private final IntConsumer send;
    private int finger = -1;
    private int zone, repeatDirection;
    private float start, last, distance, offset, holdPosition;
    private boolean moved, repeated;
    private final Runnable repeat = new Runnable() {
        @Override public void run() {
            if (finger < 0 || repeatDirection == 0 || !isEnabled()) return;
            change(repeatDirection > 0 ? UP : DOWN);
            repeated = true;
            postDelayed(this, 150);
        }
    };

    VolumeJog(Context context, IntConsumer send) {
        super(context);
        this.send = send;
        setContentDescription("PC 볼륨 조그. 위로 밀면 높이고 아래로 밀면 낮춥니다.");
        setImportantForAccessibility(IMPORTANT_FOR_ACCESSIBILITY_YES);
        setFocusable(true);
        setClickable(true);
    }

    private float dp(float value) { return value * getResources().getDisplayMetrics().density; }

    @Override protected void onDraw(Canvas canvas) {
        super.onDraw(canvas);
        float middle = getHeight() / 2f, center = getWidth() / 2f;
        float top = dp(28), bottom = getHeight() - top;
        float halfPill = Math.min(dp(63), center - dp(6));
        paint.setStyle(Paint.Style.FILL);
        paint.setColor(0xff172b30);
        canvas.drawRoundRect(center - halfPill, 0, center + halfPill, getHeight(), dp(25), dp(25), paint);
        paint.setStyle(Paint.Style.STROKE);
        paint.setStrokeWidth(dp(1));
        paint.setColor(hasFocus() ? 0xff91ddce : 0xff2c494d);
        canvas.drawRoundRect(center - halfPill, dp(.5f), center + halfPill, getHeight() - dp(.5f), dp(25), dp(25), paint);
        paint.setStyle(Paint.Style.FILL);

        float railTop = top + dp(19), railBottom = bottom - dp(19);
        paint.setColor(0xff304f53);
        canvas.drawRoundRect(center - dp(2), railTop, center + dp(2), railBottom, dp(2), dp(2), paint);
        for (int i = 0; i < 7; ++i) {
            float tick = railTop + (railBottom - railTop) * i / 6;
            float length = dp(i == 3 ? 9 : 5);
            canvas.drawRoundRect(center - dp(32) - length, tick - dp(.7f), center - dp(32), tick + dp(.7f),
                dp(1), dp(1), paint);
            canvas.drawRoundRect(center + dp(32), tick - dp(.7f), center + dp(32) + length, tick + dp(.7f),
                dp(1), dp(1), paint);
        }

        paint.setTypeface(Typeface.DEFAULT);
        paint.setTextSize(dp(23));
        paint.setTextAlign(Paint.Align.CENTER);
        paint.setColor(0xffb8ded5);
        float baseline = -(paint.ascent() + paint.descent()) / 2f;
        canvas.drawText("+", center, top + baseline, paint);
        canvas.drawText("−", center, bottom + baseline, paint);

        float knob = Math.max(railTop, Math.min(railBottom, middle + offset));
        paint.setColor(finger >= 0 ? 0xffc5f7df : 0xff82dac8);
        canvas.drawCircle(center, knob, dp(24), paint);
        paint.setColor(0xff32746c);
        for (int i = -1; i <= 1; ++i) {
            float y = knob + dp(5) * i;
            canvas.drawRoundRect(center - dp(8), y - dp(1), center + dp(8), y + dp(1), dp(1), dp(1), paint);
        }
    }

    @Override public boolean onTouchEvent(MotionEvent event) {
        if (!isEnabled()) return false;
        switch (event.getActionMasked()) {
        case MotionEvent.ACTION_DOWN:
            finger = event.getPointerId(0);
            start = last = holdPosition = event.getY();
            float middle = getHeight() / 2f;
            zone = start < middle - dp(30) ? 1 : start > middle + dp(30) ? -1 : 0;
            repeatDirection = zone;
            moved = repeated = false;
            distance = offset = 0;
            getParent().requestDisallowInterceptTouchEvent(true);
            if (zone != 0) postDelayed(repeat, 360);
            invalidate();
            return true;
        case MotionEvent.ACTION_MOVE:
            int index = event.findPointerIndex(finger);
            if (index < 0) return true;
            float y = event.getY(index);
            if (!moved && Math.abs(start - y) < dp(7)) return true;
            boolean firstMove = !moved;
            moved = true;
            distance += last - y;
            last = y;
            offset = y - start;
            int direction = offset < -dp(22) ? 1 : offset > dp(22) ? -1 : 0;
            if (firstMove || direction != repeatDirection || Math.abs(y - holdPosition) >= dp(4)) {
                removeCallbacks(repeat);
                repeatDirection = direction;
                holdPosition = y;
                if (direction != 0) postDelayed(repeat, 240);
            }
            int steps = (int)(distance / dp(18));
            distance -= steps * dp(18);
            for (int i = 0; i < Math.min(6, Math.abs(steps)); ++i) send.accept(steps > 0 ? UP : DOWN);
            if (steps != 0) performHapticFeedback(HapticFeedbackConstants.CLOCK_TICK);
            invalidate();
            return true;
        case MotionEvent.ACTION_POINTER_UP:
            if (event.getPointerId(event.getActionIndex()) == finger) end(false);
            return true;
        case MotionEvent.ACTION_UP:
            end(true);
            return true;
        case MotionEvent.ACTION_CANCEL:
            end(false);
            return true;
        default: return true;
        }
    }

    private void end(boolean tap) {
        removeCallbacks(repeat);
        if (finger >= 0 && tap && !moved && !repeated && zone != 0) {
            performClick();
            change(zone > 0 ? UP : DOWN);
        }
        finger = -1;
        repeatDirection = 0;
        offset = 0;
        getParent().requestDisallowInterceptTouchEvent(false);
        invalidate();
    }

    private void change(int command) {
        send.accept(command);
        performHapticFeedback(HapticFeedbackConstants.CLOCK_TICK);
    }

    @Override public boolean performClick() {
        super.performClick();
        return true;
    }

    @Override public boolean onKeyDown(int keyCode, KeyEvent event) {
        if (isEnabled() && (keyCode == KeyEvent.KEYCODE_DPAD_UP || keyCode == KeyEvent.KEYCODE_DPAD_DOWN)) {
            change(keyCode == KeyEvent.KEYCODE_DPAD_UP ? UP : DOWN);
            return true;
        }
        return super.onKeyDown(keyCode, event);
    }

    @Override public void onInitializeAccessibilityNodeInfo(AccessibilityNodeInfo info) {
        super.onInitializeAccessibilityNodeInfo(info);
        if (!isEnabled()) return;
        info.setScrollable(true);
        info.addAction(new AccessibilityNodeInfo.AccessibilityAction(
            AccessibilityNodeInfo.ACTION_SCROLL_FORWARD, "볼륨 높이기"));
        info.addAction(new AccessibilityNodeInfo.AccessibilityAction(
            AccessibilityNodeInfo.ACTION_SCROLL_BACKWARD, "볼륨 낮추기"));
    }

    @Override public boolean performAccessibilityAction(int action, Bundle args) {
        if (isEnabled() && (action == AccessibilityNodeInfo.ACTION_SCROLL_FORWARD ||
                action == AccessibilityNodeInfo.ACTION_SCROLL_BACKWARD)) {
            change(action == AccessibilityNodeInfo.ACTION_SCROLL_FORWARD ? UP : DOWN);
            return true;
        }
        return super.performAccessibilityAction(action, args);
    }

    @Override protected void onDetachedFromWindow() {
        removeCallbacks(repeat);
        super.onDetachedFromWindow();
    }
}
