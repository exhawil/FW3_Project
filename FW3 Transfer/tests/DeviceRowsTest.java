package com.fw3.transfer.viewer;

import java.util.*;

public final class DeviceRowsTest extends DeviceRows<DeviceRowsTest.Peer, DeviceRowsTest.Row> {
    record Peer(String id, String name, int address, boolean online) {}
    static final class Row { Peer peer; }
    private final ArrayList<Row> visible = new ArrayList<>();
    private int created, removed, moved;
    String key(Peer device) { return device.id(); }
    Row create() { ++created; return new Row(); }
    void insert(Row row, int index) { visible.add(index, row); }
    void remove(Row row) { ++removed; check(visible.remove(row)); }
    Row at(int index) { return visible.get(index); }
    void moveToEnd(Row row) { ++moved; check(visible.remove(row)); visible.add(row); }
    static void check(boolean condition) { if (!condition) throw new AssertionError(); }

    void verify(List<Peer> next) {
        var before = new HashMap<String, Row>();
        for (var row : visible) before.put(row.peer.id(), row);
        int previousCreated = created, previousRemoved = removed;
        update(next, (row, peer) -> row.peer = peer);
        check(visible.size() == next.size());
        int retained = 0;
        for (int i = 0; i < next.size(); ++i) {
            var row = visible.get(i);
            check(row.peer == next.get(i));
            var previous = before.get(row.peer.id());
            if (previous != null) { ++retained; check(row == previous); }
        }
        check(created - previousCreated == next.size() - retained);
        check(removed - previousRemoved == before.size() - retained);
    }
    public static void main(String[] args) {
        var test = new DeviceRowsTest();
        var peers = new ArrayList<Peer>();
        for (int i = 0; i < 20; ++i) peers.add(new Peer("id"+i, "PC", i, true));
        test.verify(peers);
        for (int revision = 1; revision <= 1000; ++revision) {
            int index = revision % peers.size();
            peers.set(index, new Peer("id"+index, "PC", revision+100, revision%2 == 0));
            test.verify(peers);
        }
        check(test.created == 20 && test.moved == 0 && test.removed == 0);
        System.out.println("PASS 1000 metadata/address changes, 20 initial rows, no rebuild or move");
        Random random = new Random(345);
        for (int i = 0; i < 10000; ++i) {
            Collections.shuffle(peers, random);
            test.verify(peers.subList(0, random.nextInt(peers.size()+1)));
        }
        test.verify(peers);
        try {
            test.verify(List.of(peers.get(0), peers.get(0)));
            throw new AssertionError();
        } catch (IllegalArgumentException expected) {}
        test.verify(peers);
        test.verify(List.of());
        check(test.created == test.removed);
        System.out.println("PASS 10000 reorder/add/remove updates, retained identities and duplicate rejection");
    }
}
