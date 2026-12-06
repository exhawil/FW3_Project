package com.fw3.transfer.viewer;

import android.app.AlertDialog;
import android.app.Notification;
import android.app.NotificationChannel;
import android.app.NotificationManager;
import android.app.PendingIntent;
import android.app.Service;
import android.content.Intent;
import android.content.Context;
import android.content.pm.ServiceInfo;
import android.net.ConnectivityManager;
import android.net.wifi.WifiManager;
import android.os.Handler;
import android.os.IBinder;
import android.os.Looper;
import android.text.format.Formatter;
import java.lang.ref.WeakReference;
import java.net.InetAddress;
import java.security.KeyStore;
import java.util.concurrent.CompletableFuture;
import java.util.concurrent.TimeUnit;

public final class DeviceService extends Service {
    static final String UPDATE = "com.fw3.transfer.viewer.DEVICES_UPDATED";
    static final String TRANSFER_UPDATE = "com.fw3.transfer.viewer.TRANSFER_UPDATED";
    private static final String EXIT = "com.fw3.transfer.viewer.EXIT_DEVICES";
    private static final String CHANNEL = "fw3_devices";
    private static volatile WeakReference<ViewerActivity> window = new WeakReference<>(null);
    static volatile DeviceService current;

    volatile KeyStore.PrivateKeyEntry identity;
    volatile PeerDirectory peers;
    volatile String fingerprint;
    private volatile FileInbox inbox;
    private volatile RelayRoute relay;
    private boolean relayChanged, relayReceiving;
    private volatile boolean stopped;
    private volatile String lastNotice;
    private volatile CompletableFuture<Boolean> pending;
    private final Handler main = new Handler(Looper.getMainLooper());
    private WifiManager.MulticastLock discoveryLock;

    static void showIn(ViewerActivity activity) { window = new WeakReference<>(activity); }
    static void hideFrom(ViewerActivity activity) {
        if (window.get() == activity) window = new WeakReference<>(null);
    }

    @Override public IBinder onBind(Intent intent) { return null; }

    @Override public int onStartCommand(Intent intent, int flags, int id) {
        if (intent != null && EXIT.equals(intent.getAction())) {
            var open = window.get();
            if (open != null) open.finishAndRemoveTask();
            stopService(new Intent(this, RemoteHost.class));
            stopSelf();
            return START_NOT_STICKY;
        }
        if (current == this) return START_NOT_STICKY;
        var notifications = getSystemService(NotificationManager.class);
        notifications.createNotificationChannel(new NotificationChannel(CHANNEL, "FW3 연결 및 파일 수신",
            NotificationManager.IMPORTANCE_LOW));
        startForeground(47639, notification("주변 기기 검색과 파일 수신이 켜져 있습니다."),
            ServiceInfo.FOREGROUND_SERVICE_TYPE_CONNECTED_DEVICE);
        current = this;
        var wifi = getSystemService(WifiManager.class);
        if (wifi != null) {
            discoveryLock = wifi.createMulticastLock("FW3 nearby devices");
            discoveryLock.setReferenceCounted(false);
            discoveryLock.acquire();
        }
        new Thread(this::initialize, "FW3 device identity").start();
        return START_NOT_STICKY;
    }

    private Notification notification(String status) {
        var stop = PendingIntent.getService(this, 47639, new Intent(this, DeviceService.class).setAction(EXIT),
            PendingIntent.FLAG_IMMUTABLE);
        var open = PendingIntent.getActivity(this, 47639, new Intent(this, ViewerActivity.class),
            PendingIntent.FLAG_IMMUTABLE);
        return new Notification.Builder(this, CHANNEL).setSmallIcon(R.drawable.ic_transfer_arrows)
            .setContentTitle("FW3 Transfer").setContentText(status).setContentIntent(open).setOnlyAlertOnce(true)
            .setOngoing(true).addAction(new Notification.Action.Builder(null, "종료", stop).build()).build();
    }

    private void initialize() {
        try {
            var deviceIdentity = Transport.identity();
            var deviceKey = Transport.hex(Transport.hash(Transport.publicKey(deviceIdentity)));
            var directory = new PeerDirectory(getSharedPreferences("fw3-approved-devices", MODE_PRIVATE),
                getSystemService(ConnectivityManager.class), deviceKey, deviceName(this), this::refreshUi,
                this::networkChanged);
            RelayRoute stored = null;
            try { stored = RelayPreferences.load(this); }
            catch (Exception failure) { report("저장된 중계 키를 열 수 없습니다. 설정에서 다시 입력하세요."); }
            final RelayRoute settings = stored;
            main.post(() -> {
                if (stopped) return;
                fingerprint = deviceKey;
                identity = deviceIdentity;
                peers = directory;
                inbox = new FileInbox(this, deviceIdentity);
                directory.start();
                inbox.start();
                if (relayChanged) applyRelay(relay, relayReceiving);
                else applyRelay(settings, RelayPreferences.receiving(this));
            });
        } catch (Exception failure) {
            report("기기 인증 키를 준비하지 못했습니다.");
        }
    }

    void refreshUi() { sendBroadcast(new Intent(UPDATE).setPackage(getPackageName())); }

    private void networkChanged() {
        RelayRoute.networkChanged();
        main.post(() -> {
            if (stopped) return;
            RemoteHost.reconnectRelayWait();
            var directory = peers;
            if (directory != null) directory.reconnectRelay();
            var receiver = inbox;
            if (receiver != null) receiver.reconnectRelay();
        });
    }

    static void lanConnectionFailed(String peer, InetAddress address, long started) {
        var service = current;
        var directory = service == null ? null : service.peers;
        if (directory != null && !service.stopped) directory.connectionFailed(peer, address, started);
    }
    void refreshTransferUi() {
        if (!stopped) sendBroadcast(new Intent(TRANSFER_UPDATE).setPackage(getPackageName()));
    }

    static String deviceName(Context context) {
        return context.getSharedPreferences("fw3-options", MODE_PRIVATE).getString("deviceName", PeerDirectory.DEFAULT_NAME);
    }

    static void rename(Context context, String value) {
        String name = value.trim();
        if (name.isEmpty() || name.length() > 47 || name.codePoints().allMatch(Character::isWhitespace) ||
            name.codePoints().anyMatch(code -> Character.isISOControl(code) || code == 0x2063 ||
                (code >= 0x202a && code <= 0x202e) || (code >= 0x2066 && code <= 0x2069)))
            throw new IllegalArgumentException("기기 이름은 1~47자의 일반 문자로 입력하세요.");
        context.getSharedPreferences("fw3-options", MODE_PRIVATE).edit().putString("deviceName", name).apply();
        var service = current;
        if (service != null && service.peers != null) service.peers.setName(name);
    }
    String takeNotice() { String message = lastNotice; lastNotice = null; return message; }

    void report(String message) {
        if (stopped) return;
        main.post(() -> {
            if (stopped) return;
            lastNotice = message;
            getSystemService(NotificationManager.class).notify(47639, notification(message));
            refreshUi();
        });
    }

    RelayRoute relayRoute() { return relay; }

    FileTransfer activeReceive() {
        var receiver = inbox;
        return receiver == null ? null : receiver.activeTransfer();
    }

    boolean relayContact(String key) {
        var directory = peers;
        return !stopped && directory != null && directory.relayPeer(key);
    }

    void setRelay(RelayRoute route, boolean receive) {
        relayChanged = true;
        applyRelay(route, receive);
    }

    private void applyRelay(RelayRoute route, boolean receive) {
        relay = route;
        relayReceiving = receive;
        var directory = peers;
        if (directory != null && !stopped) directory.setRelayRoute(route);
        var receiver = inbox;
        if (receiver != null && !stopped) {
            if (route != null && receive && fingerprint != null) receiver.startRelay(route, fingerprint);
            else receiver.stopRelay(false);
        }
        refreshUi();
    }

    boolean approve(String key, String filename, long size, int count) throws Exception {
        var directory = peers;
        if (stopped || directory == null || !directory.paired(key)) return false;
        if (directory.automatic(key)) return true;
        var decision = new CompletableFuture<Boolean>();
        pending = decision;
        main.post(() -> {
            var activity = window.get();
            var peer = directory.device(key);
            if (stopped || decision.isDone() || activity == null || activity.isFinishing() || peer == null) {
                decision.complete(false);
                return;
            }
            String title = count == 1 ? filename : filename + " 외 " + (count - 1) + "개";
            var dialog = new AlertDialog.Builder(activity).setTitle(peer.name() + "에서 보낸 파일")
                .setMessage(title + "\n" + Formatter.formatFileSize(activity, size))
                .setPositiveButton("받기", (d, i) -> decision.complete(true))
                .setNegativeButton("거절", (d, i) -> decision.complete(false))
                .setOnCancelListener(d -> decision.complete(false)).show();
            decision.whenComplete((ignored, error) -> main.post(dialog::dismiss));
        });
        try { return decision.get(82, TimeUnit.SECONDS); }
        catch (java.util.concurrent.TimeoutException expired) { return false; }
        finally { decision.complete(false); pending = null; }
    }

    @Override public void onDestroy() {
        stopped = true;
        if (current == this) current = null;
        var decision = pending;
        if (decision != null) decision.complete(false);
        if (peers != null) peers.close();
        if (inbox != null) inbox.close();
        if (discoveryLock != null && discoveryLock.isHeld()) discoveryLock.release();
        refreshUi();
        super.onDestroy();
    }
}
