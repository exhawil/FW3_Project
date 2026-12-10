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
import android.net.Uri;
import android.net.wifi.WifiManager;
import android.os.Handler;
import android.os.IBinder;
import android.os.Looper;
import android.text.format.Formatter;
import java.lang.ref.WeakReference;
import java.net.InetAddress;
import java.security.KeyStore;
import java.nio.charset.StandardCharsets;
import java.util.HashSet;
import java.util.Set;
import java.util.UUID;
import java.util.concurrent.CompletableFuture;
import java.util.concurrent.TimeUnit;

public final class DeviceService extends Service {
    static final String UPDATE = "com.fw3.transfer.viewer.DEVICES_UPDATED";
    private static final String EXIT = "com.fw3.transfer.viewer.EXIT_DEVICES";
    private static final String CHANNEL = "fw3_devices";
    private static final String FILE_CHANNEL = "fw3_file_requests";
    private static final String ACCEPT_FILE = "com.fw3.transfer.viewer.ACCEPT_FILE";
    private static final String DECLINE_FILE = "com.fw3.transfer.viewer.DECLINE_FILE";
    private static final int FILE_NOTIFICATION = 47644;
    private static volatile WeakReference<ViewerActivity> window = new WeakReference<>(null);
    static volatile DeviceService current;

    volatile KeyStore.PrivateKeyEntry identity;
    volatile PeerDirectory peers;
    volatile String fingerprint;
    private volatile FileInbox inbox;
    private volatile RelayEnrollment enrollment;
    private volatile RelayRoute relay;
    private boolean relayChanged, relayReceiving;
    private volatile boolean stopped;
    private volatile String lastNotice;
    private final Handler main = new Handler(Looper.getMainLooper());
    private WifiManager.MulticastLock discoveryLock;
    private final Set<String> shownInvitations = new HashSet<>();
    private RelayPrompt relayPrompt;
    private AlertDialog relayDialog;
    private FilePrompt filePrompt;
    private AlertDialog fileDialog;

    private record RelayPrompt(RelayEnrollment.Offer offer, CompletableFuture<Boolean> decision) {}
    private record FilePrompt(Uri token, String key, String title, String details, CompletableFuture<Boolean> decision) {}

    static void showIn(ViewerActivity activity) {
        window = new WeakReference<>(activity);
        var service = current;
        if (service != null) {
            service.showRelayPrompt();
            service.presentFilePrompt();
        }
    }
    static void hideFrom(ViewerActivity activity) {
        if (window.get() == activity) {
            window = new WeakReference<>(null);
            var service = current;
            if (service != null) {
                service.dismissRelayDialog();
                service.presentFilePrompt();
            }
        }
    }

    @Override public IBinder onBind(Intent intent) { return null; }

    @Override public int onStartCommand(Intent intent, int flags, int id) {
        String action = intent == null ? null : intent.getAction();
        if (ACCEPT_FILE.equals(action) || DECLINE_FILE.equals(action)) {
            var prompt = filePrompt;
            if (prompt != null && prompt.token().equals(intent.getData()))
                answerFilePrompt(prompt, ACCEPT_FILE.equals(action));
            if (current != this) stopSelf(id);
            return START_NOT_STICKY;
        }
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
        notifications.createNotificationChannel(new NotificationChannel(FILE_CHANNEL, "파일 받기 요청",
            NotificationManager.IMPORTANCE_HIGH));
        startForeground(47639, notification("주변 기기 검색과 파일 수신이 켜져 있습니다."),
            ServiceInfo.FOREGROUND_SERVICE_TYPE_CONNECTED_DEVICE);
        current = this;
        DownloadFolder.clearUnusedAsync(this);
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
            .setStyle(new Notification.BigTextStyle().bigText(status))
            .setOngoing(true).addAction(new Notification.Action.Builder(null, "종료", stop).build()).build();
    }

    private void initialize() {
        try {
            var deviceIdentity = Transport.identity();
            var deviceKey = Transport.hex(Transport.hash(Transport.publicKey(deviceIdentity)));
            var directory = new PeerDirectory(getSharedPreferences("fw3-approved-devices", MODE_PRIVATE),
                getSystemService(ConnectivityManager.class), deviceKey, deviceIdentity, deviceName(this),
                getPackageManager().getPackageInfo(getPackageName(), 0).versionName, this::peersChanged,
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
                enrollment = new RelayEnrollment(this, deviceIdentity, directory, deviceKey);
                directory.start();
                inbox.start();
                enrollment.start();
                if (relayChanged) applyRelay(relay, relayReceiving);
                else applyRelay(settings, RelayPreferences.receiving(this));
            });
        } catch (Exception failure) {
            report("기기 인증 키를 준비하지 못했습니다.");
        }
    }

    void refreshUi() { sendBroadcast(new Intent(UPDATE).setPackage(getPackageName())); }

    private void peersChanged() {
        if (stopped) return;
        refreshUi();
        var invitations = enrollment;
        if (invitations != null) invitations.discover();
    }

    private void networkChanged() {
        if (stopped) return;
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
        var activity = window.get();
        if (!stopped && activity != null) activity.incomingTransferChanged();
    }

    static String deviceName(Context context) {
        return context.getSharedPreferences("fw3-options", MODE_PRIVATE).getString("deviceName", PeerDirectory.DEFAULT_NAME);
    }

    static boolean automaticFiles(Context context) {
        return context.getSharedPreferences("fw3-options", MODE_PRIVATE).getBoolean("automaticFiles", false);
    }

    static void setAutomaticFiles(Context context, boolean enabled) {
        context.getSharedPreferences("fw3-options", MODE_PRIVATE).edit().putBoolean("automaticFiles", enabled).apply();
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
        var previous = relay;
        if (previous != null && previous.sameRoute(route)) route = previous;
        relay = route;
        relayReceiving = receive;
        var directory = peers;
        if (directory != null && !stopped) directory.setRelayRoute(route);
        var receiver = inbox;
        if (receiver != null && !stopped) {
            if (route != null && receive && fingerprint != null) receiver.startRelay(route, fingerprint);
            else receiver.stopRelay(false);
        }
        var invitations = enrollment;
        if (invitations != null) invitations.discover();
        refreshUi();
    }

    private boolean compatibleRelay(RelayEnrollment.Offer offer) {
        var route = relay;
        return route == null ? offer.hosted() : route.host().equalsIgnoreCase(offer.host()) && route.port() == offer.port();
    }

    boolean approveRelayEnrollment(RelayEnrollment.Offer offer) throws Exception {
        var decision = new CompletableFuture<Boolean>();
        main.post(() -> {
            var directory = peers;
            if (stopped || directory == null || !compatibleRelay(offer) || decision.isDone()) {
                decision.complete(false);
            } else if (!offer.hosted() && directory.relayPeer(offer.peer())) {
                decision.complete(true);
            } else if (shownInvitations.size() >= 64 || !shownInvitations.add(offer.peer())) {
                decision.complete(false);
            } else {
                var prompt = new RelayPrompt(offer, decision);
                relayPrompt = prompt;
                decision.whenComplete((accepted, failure) -> main.post(() -> clearRelayPrompt(prompt)));
                if (window.get() == null) report(offer.name() + "의 외부망 등록 요청. 앱을 열어 확인하세요.");
                showRelayPrompt();
            }
        });
        try { return decision.get(75, TimeUnit.SECONDS); }
        catch (java.util.concurrent.TimeoutException expired) { return false; }
        finally { decision.complete(false); }
    }

    private void showRelayPrompt() {
        var prompt = relayPrompt;
        var activity = window.get();
        if (prompt == null || prompt.decision().isDone() || stopped ||
                activity == null || activity.isFinishing()) return;
        if (relayDialog != null && relayDialog.getOwnerActivity() == activity) return;
        dismissRelayDialog();
        var offer = prompt.offer();
        relayDialog = new AlertDialog.Builder(activity).setTitle(offer.name() + " 외부망 등록")
            .setMessage(offer.host() + ":" + offer.port() + "\n기기 키 " + offer.peer().substring(0, 12))
            .setPositiveButton("승인", (d, i) -> prompt.decision().complete(true))
            .setNegativeButton("거절", (d, i) -> prompt.decision().complete(false))
            .setOnCancelListener(d -> prompt.decision().complete(false)).show();
        relayDialog.setOwnerActivity(activity);
    }

    private void dismissRelayDialog() {
        if (relayDialog == null) return;
        relayDialog.dismiss();
        relayDialog = null;
    }

    private void clearRelayPrompt(RelayPrompt prompt) {
        if (relayPrompt != prompt) return;
        relayPrompt = null;
        dismissRelayDialog();
    }

    boolean applyRelayEnrollment(RelayEnrollment.Offer offer, byte[] secret) throws Exception {
        RelayRoute received = offer.hosted() ? RelayRoute.parse(offer.host(), offer.port(),
            new String(secret, StandardCharsets.US_ASCII)) : null;
        var result = new CompletableFuture<Boolean>();
        main.post(() -> {
            try {
                if (stopped || peers == null || !compatibleRelay(offer) || result.isDone()) {
                    result.complete(false);
                    return;
                }
                boolean update = received != null && (relay == null || !received.sameKey(relay));
                boolean receive = RelayPreferences.receiving(this);
                if (update) RelayPreferences.save(this, received, receive);
                peers.rememberRelay(offer.peer(), offer.name(), offer.android());
                if (update) setRelay(received, receive);
                report(offer.name() + "을(를) 외부망 기기로 등록했습니다.");
                result.complete(true);
            } catch (Exception error) { result.complete(false); }
        });
        try { return result.get(8, TimeUnit.SECONDS); }
        catch (java.util.concurrent.TimeoutException expired) { return false; }
        finally { result.complete(false); }
    }

    boolean approve(Transport transport, String key, String filename, long size, int count,
                    CompletableFuture<Boolean> decision) throws Exception {
        var directory = peers;
        if (stopped || directory == null || !directory.paired(key)) return false;
        if (automaticFiles(this) || directory.automatic(key)) return true;
        if (!main.post(() -> {
            if (stopped || decision.isDone() || !directory.paired(key) ||
                (filePrompt != null && !filePrompt.decision().isDone())) {
                decision.complete(false);
                return;
            }
            var peer = directory.device(key);
            if (peer == null) {
                decision.complete(false);
                return;
            }
            if (filePrompt != null) clearFilePrompt(filePrompt);
            String label = count == 1 ? filename : filename + " 외 " + (count - 1) + "개";
            var prompt = new FilePrompt(Uri.fromParts("fw3-file-request", UUID.randomUUID().toString(), null), key,
                peer.name() + "에서 보낸 파일", label + "\n" + Formatter.formatFileSize(this, size), decision);
            filePrompt = prompt;
            decision.whenComplete((ignored, error) -> main.post(() -> clearFilePrompt(prompt)));
            presentFilePrompt();
        })) {
            decision.complete(false);
            return false;
        }
        return transport.awaitFileApproval(decision, 82_000);
    }

    private void answerFilePrompt(FilePrompt prompt, boolean accept) {
        var directory = peers;
        prompt.decision().complete(accept && !stopped && directory != null && directory.paired(prompt.key()));
    }

    private void presentFilePrompt() {
        var prompt = filePrompt;
        if (prompt == null || prompt.decision().isDone() || stopped) return;
        var notifications = getSystemService(NotificationManager.class);
        var activity = window.get();
        if (activity == null || activity.isFinishing() || activity.isDestroyed()) {
            dismissFileDialog();
            if (!notifications.areNotificationsEnabled()) return;
            var open = PendingIntent.getActivity(this, FILE_NOTIFICATION, new Intent(this, ViewerActivity.class),
                PendingIntent.FLAG_IMMUTABLE);
            notifications.notify(FILE_NOTIFICATION, new Notification.Builder(this, FILE_CHANNEL)
                .setSmallIcon(R.drawable.ic_transfer_arrows).setContentTitle(prompt.title())
                .setContentText(prompt.details()).setContentIntent(open).setOnlyAlertOnce(true)
                .setVisibility(Notification.VISIBILITY_PRIVATE)
                .addAction(new Notification.Action.Builder(null, "받기", fileAction(prompt, ACCEPT_FILE)).build())
                .addAction(new Notification.Action.Builder(null, "거절", fileAction(prompt, DECLINE_FILE)).build())
                .build());
        } else {
            notifications.cancel(FILE_NOTIFICATION);
            if (fileDialog != null) return;
            fileDialog = new AlertDialog.Builder(activity).setTitle(prompt.title()).setMessage(prompt.details())
                .setPositiveButton("받기", (d, i) -> answerFilePrompt(prompt, true))
                .setNegativeButton("거절", (d, i) -> answerFilePrompt(prompt, false))
                .setOnCancelListener(d -> answerFilePrompt(prompt, false)).show();
        }
    }

    private PendingIntent fileAction(FilePrompt prompt, String action) {
        return PendingIntent.getService(this, FILE_NOTIFICATION, new Intent(this, DeviceService.class)
            .setAction(action).setData(prompt.token()), PendingIntent.FLAG_IMMUTABLE);
    }

    private void dismissFileDialog() {
        if (fileDialog == null) return;
        fileDialog.dismiss();
        fileDialog = null;
    }

    private void clearFilePrompt(FilePrompt prompt) {
        if (filePrompt != prompt) return;
        filePrompt = null;
        dismissFileDialog();
        getSystemService(NotificationManager.class).cancel(FILE_NOTIFICATION);
    }

    @Override public void onDestroy() {
        stopped = true;
        if (current == this) current = null;
        if (filePrompt != null) {
            answerFilePrompt(filePrompt, false);
            clearFilePrompt(filePrompt);
        }
        if (relayPrompt != null) {
            var prompt = relayPrompt;
            clearRelayPrompt(prompt);
            prompt.decision().complete(false);
        }
        if (peers != null) peers.close();
        if (inbox != null) inbox.close();
        if (enrollment != null) enrollment.close();
        if (discoveryLock != null && discoveryLock.isHeld()) discoveryLock.release();
        refreshUi();
        super.onDestroy();
    }
}
