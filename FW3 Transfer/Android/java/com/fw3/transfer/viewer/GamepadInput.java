package com.fw3.transfer.viewer;

import android.view.InputDevice;
import android.view.KeyEvent;
import android.view.MotionEvent;
import java.util.Arrays;
import java.util.function.Consumer;

final class GamepadInput {
    private static final byte MESSAGE = 23;
    private static final int REPORT_SIZE = 12;
    static boolean sameButtonsAndTriggers(byte[] previous, byte[] next) {
        if (!isReport(previous) || !isReport(next)) return false;
        for (int index = 5; index < 9; index++) {
            if (previous[index] != next[index]) return false;
        }
        return true;
    }

    static boolean isReport(byte[] packet) {
        return packet.length == 5 + REPORT_SIZE && packet[0] == MESSAGE;
    }
    private static final int HAT_UP = 1, HAT_DOWN = 2, HAT_LEFT = 4, HAT_RIGHT = 8;
    private final Consumer<byte[]> send;
    private int deviceId = -1, keys, hat;
    private boolean leftTriggerDown, rightTriggerDown;
    private int leftTrigger, rightTrigger, leftX, leftY, rightX, rightY;
    private byte[] last;

    GamepadInput(Consumer<byte[]> send) { this.send = send; }

    boolean key(KeyEvent event) {
        var device = event.getDevice();
        if (device == null || (!event.isFromSource(InputDevice.SOURCE_GAMEPAD) &&
            !(event.isFromSource(InputDevice.SOURCE_DPAD) && device.supportsSource(InputDevice.SOURCE_GAMEPAD))))
            return false;
        if (event.getAction() != KeyEvent.ACTION_DOWN && event.getAction() != KeyEvent.ACTION_UP) return false;
        final boolean pressed = event.getAction() == KeyEvent.ACTION_DOWN;
        final int code = event.getKeyCode();
        final int mask = switch (code) {
            case KeyEvent.KEYCODE_DPAD_UP -> HAT_UP;
            case KeyEvent.KEYCODE_DPAD_DOWN -> HAT_DOWN;
            case KeyEvent.KEYCODE_DPAD_LEFT -> HAT_LEFT;
            case KeyEvent.KEYCODE_DPAD_RIGHT -> HAT_RIGHT;
            case KeyEvent.KEYCODE_BUTTON_START -> 0x10;
            case KeyEvent.KEYCODE_BUTTON_SELECT -> 0x20;
            case KeyEvent.KEYCODE_BUTTON_THUMBL -> 0x40;
            case KeyEvent.KEYCODE_BUTTON_THUMBR -> 0x80;
            case KeyEvent.KEYCODE_BUTTON_L1 -> 0x100;
            case KeyEvent.KEYCODE_BUTTON_R1 -> 0x200;
            case KeyEvent.KEYCODE_BUTTON_A -> 0x1000;
            case KeyEvent.KEYCODE_BUTTON_B -> 0x2000;
            case KeyEvent.KEYCODE_BUTTON_X -> 0x4000;
            case KeyEvent.KEYCODE_BUTTON_Y -> 0x8000;
            default -> 0;
        };
        if (mask == 0 && code != KeyEvent.KEYCODE_BUTTON_L2 && code != KeyEvent.KEYCODE_BUTTON_R2) return false;
        if (!claim(event.getDeviceId())) return true;
        if (mask != 0) keys = pressed ? keys | mask : keys & ~mask;
        else if (code == KeyEvent.KEYCODE_BUTTON_L2 && !hasTrigger(device, MotionEvent.AXIS_LTRIGGER, MotionEvent.AXIS_BRAKE))
            leftTriggerDown = pressed;
        else if (code == KeyEvent.KEYCODE_BUTTON_R2 && !hasTrigger(device, MotionEvent.AXIS_RTRIGGER, MotionEvent.AXIS_GAS))
            rightTriggerDown = pressed;
        publish();
        return true;
    }

    boolean motion(MotionEvent event) {
        if (!event.isFromSource(InputDevice.SOURCE_JOYSTICK) || event.getActionMasked() != MotionEvent.ACTION_MOVE)
            return false;
        if (!claim(event.getDeviceId())) return true;
        var device = event.getDevice();
        if (device == null) return false;
        leftX = stick(event, MotionEvent.AXIS_X);
        leftY = -stick(event, MotionEvent.AXIS_Y);
        rightX = stick(event, preferredAxis(device, MotionEvent.AXIS_Z, MotionEvent.AXIS_RX));
        rightY = -stick(event, preferredAxis(device, MotionEvent.AXIS_RZ, MotionEvent.AXIS_RY));
        leftTrigger = trigger(event, MotionEvent.AXIS_LTRIGGER, MotionEvent.AXIS_BRAKE);
        rightTrigger = trigger(event, MotionEvent.AXIS_RTRIGGER, MotionEvent.AXIS_GAS);
        float x = event.getAxisValue(MotionEvent.AXIS_HAT_X), y = event.getAxisValue(MotionEvent.AXIS_HAT_Y);
        hat = (x < -0.5f ? HAT_LEFT : x > 0.5f ? HAT_RIGHT : 0) |
              (y < -0.5f ? HAT_UP : y > 0.5f ? HAT_DOWN : 0);
        publish();
        return true;
    }

    void reset() {
        clearState();
        if (last != null) publish();
    }

    byte[] resetForFocusLoss() {
        clearState();
        last = report();
        return last;
    }

    private void clearState() {
        deviceId = -1;
        keys = hat = leftTrigger = rightTrigger = leftX = leftY = rightX = rightY = 0;
        leftTriggerDown = rightTriggerDown = false;
    }

    void removed(int id) { if (deviceId == id) reset(); }
    void refresh() { if (last != null) send.accept(last); }

    private boolean claim(int id) {
        if (deviceId == -1) deviceId = id;
        return deviceId == id;
    }

    private static InputDevice.MotionRange range(InputDevice device, int axis) {
        return device.getMotionRange(axis, InputDevice.SOURCE_JOYSTICK);
    }

    private static int preferredAxis(InputDevice device, int primary, int alternative) {
        return range(device, primary) != null ? primary : alternative;
    }

    private static boolean hasTrigger(InputDevice device, int primary, int alternative) {
        return range(device, primary) != null || range(device, alternative) != null;
    }

    private static int stick(MotionEvent event, int axis) {
        var bounds = event.getDevice().getMotionRange(axis, event.getSource());
        if (bounds == null) return 0;
        float value = event.getAxisValue(axis);
        if (Math.abs(value) <= bounds.getFlat()) return 0;
        float scale = value < 0 ? -bounds.getMin() : bounds.getMax();
        if (scale <= 0) return 0;
        return Math.round(32767 * Math.max(-1f, Math.min(1f, value / scale)));
    }

    private static int trigger(MotionEvent event, int primary, int alternative) {
        int axis = preferredAxis(event.getDevice(), primary, alternative);
        var bounds = event.getDevice().getMotionRange(axis, event.getSource());
        if (bounds == null || bounds.getRange() <= 0) return 0;
        float value = (event.getAxisValue(axis) - bounds.getMin()) / bounds.getRange();
        return Math.round(255 * Math.max(0f, Math.min(1f, value)));
    }

    private static void field(byte[] data, int offset, int value) {
        data[offset] = (byte)value;
        data[offset + 1] = (byte)(value >>> 8);
    }

    private byte[] report() {
        byte[] packet = new byte[5 + REPORT_SIZE];
        packet[0] = MESSAGE;
        packet[1] = REPORT_SIZE;
        int buttons = keys | hat;
        if ((buttons & 3) == 3) buttons &= ~3;
        if ((buttons & 12) == 12) buttons &= ~12;
        field(packet, 5, buttons);
        packet[7] = (byte)(leftTriggerDown ? 255 : leftTrigger);
        packet[8] = (byte)(rightTriggerDown ? 255 : rightTrigger);
        field(packet, 9, leftX);
        field(packet, 11, leftY);
        field(packet, 13, rightX);
        field(packet, 15, rightY);
        return packet;
    }

    private void publish() {
        byte[] packet = report();
        if (!Arrays.equals(last, packet)) {
            last = packet;
            send.accept(packet);
        }
    }
}
