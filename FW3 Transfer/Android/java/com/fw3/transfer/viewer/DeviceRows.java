package com.fw3.transfer.viewer;

import java.util.LinkedHashMap;
import java.util.List;
import java.util.function.BiConsumer;

// Preserve attached views (and their input/accessibility focus) across
// advertisements. The parent contains only device rows, in display order.
abstract class DeviceRows<D, R> {
    private LinkedHashMap<String, R> attached = new LinkedHashMap<>();
    abstract String key(D device);
    abstract R create();
    abstract void insert(R row, int index);
    abstract void remove(R row);
    abstract R at(int index);
    abstract void moveToEnd(R row);

    final void update(List<D> devices, BiConsumer<R, D> bind) {
        if (devices.size() == attached.size()) {
            var order = attached.keySet().iterator();
            int same = 0;
            while (same < devices.size() && order.next().equals(key(devices.get(same)))) ++same;
            if (same == devices.size()) {
                int index = 0;
                for (var row : attached.values()) bind.accept(row, devices.get(index++));
                return;
            }
        }
        var next = new LinkedHashMap<String, R>();
        for (var device : devices) {
            var id = key(device);
            if (next.containsKey(id)) throw new IllegalArgumentException("Duplicate device key");
            var row = attached.get(id);
            next.put(id, row == null ? create() : row);
        }
        for (var old : attached.entrySet())
            if (!next.containsKey(old.getKey())) remove(old.getValue());
        int index = 0;
        for (var entry : next.entrySet()) {
            var row = entry.getValue();
            bind.accept(row, devices.get(index));
            if (!attached.containsKey(entry.getKey())) insert(row, index);
            ++index;
        }
        // Keep the longest prefix already in relative order, then move
        // the remaining rows to the end without detaching any retained row.
        int scan = 0;
        for (var row : next.values()) {
            while (scan < next.size() && at(scan) != row) ++scan;
            if (scan < next.size()) ++scan;
            else moveToEnd(row);
        }
        attached = next;
    }
}
