package com.fw3.transfer.viewer;

import android.app.Notification;
import android.app.NotificationChannel;
import android.app.NotificationManager;
import android.app.PendingIntent;
import android.app.Service;
import android.content.Intent;
import android.content.pm.ServiceInfo;
import android.hardware.display.DisplayManager;
import android.hardware.display.VirtualDisplay;
import android.media.MediaCodec;
import android.media.MediaCodecInfo;
import android.media.MediaFormat;
import android.media.projection.MediaProjection;
import android.media.projection.MediaProjectionManager;
import android.os.Build;
import android.os.Bundle;
import android.os.Handler;
import android.os.IBinder;
import android.os.Looper;
import android.os.SystemClock;
import android.util.Log;
import android.view.Surface;
import android.widget.Toast;

import java.io.IOException;
import java.io.ByteArrayOutputStream;
import java.net.InetAddress;
import java.net.InetSocketAddress;
import java.net.Socket;
import java.nio.ByteBuffer;
import java.nio.charset.StandardCharsets;
import java.security.KeyStore;
import java.security.Principal;
import java.security.PrivateKey;
import java.security.cert.X509Certificate;
import java.util.Arrays;
import java.util.concurrent.atomic.AtomicBoolean;
import java.util.concurrent.atomic.AtomicReference;
import java.util.concurrent.locks.ReentrantLock;
import javax.net.ssl.SSLContext;
import javax.net.ssl.SSLServerSocket;
import javax.net.ssl.SSLSocket;
import javax.net.ssl.X509ExtendedKeyManager;

public final class RemoteHost extends Service {
    private static final int PORT = 47640;
    private static final String CHANNEL = "fw3_screen_share";
    static final String STOP = "com.fw3.transfer.viewer.STOP_SCREEN_SHARE";
    static final String STATE_CHANGED = "com.fw3.transfer.viewer.SCREEN_SHARE_CHANGED";
    private static final int READY = 1, FRAME = 3, STATUS = 10, CODEC = 11, AUDIO = 13, AUDIO_STATUS = 15, RATE = 16;
    private static final byte[] EMPTY = new byte[0];
    static volatile boolean running;
    private static volatile RemoteHost relayHost;

    private native static int[] authenticate(Transport transport, String key) throws IOException;
    private native static void sendMessage(Transport transport, int type, byte[] payload) throws IOException;
    private native static void sendTimedFrame(Transport transport, byte[] payload, int sequence, long timestamp)
            throws IOException;
    private native static byte[] receiveMessage(Transport transport) throws IOException;
    private final Handler main = new Handler(Looper.getMainLooper());
    private final MediaProjection.Callback projectionCallback = new MediaProjection.Callback() {
        @Override public void onStop() { stopSelf(); }
        @Override public void onCapturedContentResize(int width, int height) {
            screenWidth = width;
            screenHeight = height;
        }
    };
    private final Object output = new Object();
    private final ReentrantLock screenSession = new ReentrantLock();
    private volatile SSLServerSocket listener;
    private volatile Socket lanClient, relayClient;
    private final AtomicReference<Socket> relayWaiting = new AtomicReference<>();
    private volatile boolean stopped;
    private MediaProjection projection;
    // Shared by sequential sessions for the lifetime of the approved projection.
    private VirtualDisplay display;
    private volatile int screenWidth, screenHeight;

    @Override public IBinder onBind(Intent request) { return null; }

    @Override public int onStartCommand(Intent intent, int flags, int startId) {
        if (intent == null || STOP.equals(intent.getAction())) { stopSelf(); return START_NOT_STICKY; }
        if (running) return START_NOT_STICKY;
        var notificationManager = getSystemService(NotificationManager.class);
        notificationManager.createNotificationChannel(new NotificationChannel(CHANNEL, "FW3 화면 공유",
            NotificationManager.IMPORTANCE_LOW));
        startForeground(47640, notification("등록한 PC의 원격 연결을 기다리는 중"),
            ServiceInfo.FOREGROUND_SERVICE_TYPE_MEDIA_PROJECTION);
        try {
            var mgr = getSystemService(MediaProjectionManager.class);
            var permission = projectionPermission(intent);
            if (permission == null) throw new IOException("화면 공유 권한을 다시 승인하세요.");
            projection = mgr.getMediaProjection(intent.getIntExtra("result", 0), permission);
            if (projection == null) throw new IOException("화면 공유가 허용되지 않았습니다.");
            screenWidth = intent.getIntExtra("width", 0);
            screenHeight = intent.getIntExtra("height", 0);
            int density = intent.getIntExtra("density", 0);
            projection.registerCallback(projectionCallback, main);
            byte[] relayKey = intent.getByteArrayExtra("relayKey");
            final RelayRoute route;
            try {
                route = relayKey == null ? null : RelayRoute.parse(intent.getStringExtra("relayHost"),
                    intent.getIntExtra("relayPort", 0), Transport.hex(relayKey));
            } finally {
                if (relayKey != null) {
                    Arrays.fill(relayKey, (byte) 0);
                    intent.removeExtra("relayKey");
                }
            }
            String address = intent.getStringExtra("host");
            InetAddress expected = address == null && route != null ? null : Transport.lanAddress(address);
            String key = intent.getStringExtra("key");
            if (key == null || !key.matches("[0-9a-f]{64}") || screenWidth < 1 || screenHeight < 1 || density < 1)
                throw new IOException("이 기기의 화면과 등록한 PC 설정을 확인하세요.");
            running = true;
            if (route != null) relayHost = this;
            publishState();
            new Thread(() -> host(expected, key, density, route), "FW3 Android screen host").start();
        } catch (Exception error) {
            showError(error);
            stopSelf();
        }
        return START_NOT_STICKY;
    }

    @SuppressWarnings("deprecation")
    private static Intent projectionPermission(Intent request) {
        if (Build.VERSION.SDK_INT >= 33) return request.getParcelableExtra("projection", Intent.class);
        return request.getParcelableExtra("projection") instanceof Intent permission ? permission : null;
    }

    private Notification notification(String status) {
        var stop = PendingIntent.getService(this, 1, new Intent(this, RemoteHost.class).setAction(STOP),
            PendingIntent.FLAG_IMMUTABLE);
        var open = PendingIntent.getActivity(this, 2, new Intent(this, ViewerActivity.class),
            PendingIntent.FLAG_IMMUTABLE);
        return new Notification.Builder(this, CHANNEL).setSmallIcon(R.drawable.ic_transfer_arrows)
            .setContentTitle("FW3 Transfer 화면 공유").setContentText(status).setContentIntent(open)
            .setOngoing(true).addAction(new Notification.Action.Builder(null, "공유 중지", stop).build()).build();
    }

    private void showError(Exception failure) {
        Log.i("FW3Host", "Session ended: " + failure.getMessage());
        main.post(() -> Toast.makeText(this, failure.getMessage(), Toast.LENGTH_SHORT).show());
    }

    private void publishState() {
        sendBroadcast(new Intent(STATE_CHANGED).setPackage(getPackageName()));
    }

    private void updateNotification(String status) {
        main.post(() -> {
            if (!stopped) getSystemService(NotificationManager.class).notify(47640, notification(status));
        });
    }

    static SSLContext tls(KeyStore.PrivateKeyEntry identity) throws Exception {
        var context = SSLContext.getInstance("TLS");
        var keys = new X509ExtendedKeyManager() {
            @Override public String[] getClientAliases(String type, Principal[] issuers) { return null; }
            @Override public String chooseClientAlias(String[] type, Principal[] issuers, Socket socket) { return null; }
            @Override public String[] getServerAliases(String type, Principal[] issuers) {
                return "EC".equals(type) ? new String[]{"fw3"} : null;
            }
            @Override public String chooseServerAlias(String type, Principal[] issuers, Socket socket) {
                return "EC".equals(type) ? "fw3" : null;
            }
            @Override public X509Certificate[] getCertificateChain(String alias) {
                return "fw3".equals(alias) ? new X509Certificate[]{(X509Certificate) identity.getCertificate()} : null;
            }
            @Override public PrivateKey getPrivateKey(String alias) {
                return "fw3".equals(alias) ? identity.getPrivateKey() : null;
            }
        };
        context.init(new X509ExtendedKeyManager[]{keys}, null, null);
        return context;
    }

    private void host(InetAddress expected, String key, int density, RelayRoute route) {
        try {
            var identity = Transport.identity();
            var tlsContext = tls(Transport.hostTlsIdentity());
            if (route == null) {
                hostLan(expected, key, density, identity, tlsContext);
            } else {
                var relayWorker = new Thread(() -> {
                    try { hostRelay(key, density, identity, tlsContext, route); }
                    catch (Exception error) { if (!stopped) showError(error); }
                }, "FW3 Android screen relay");
                relayWorker.start();
                try { hostLan(null, key, density, identity, tlsContext); }
                catch (Exception error) { if (!stopped) Log.i("FW3Host", "LAN screen listener: " + error.getMessage()); }
                finally { relayWorker.join(); }
            }
        } catch (Exception error) {
            if (!stopped) showError(error);
        } finally {
            try { if (display != null) display.release(); }
            finally { stopSelf(); }
        }
    }

    private void hostLan(InetAddress expected, String key, int density, KeyStore.PrivateKeyEntry identity,
                         SSLContext tlsContext) throws Exception {
        try (var server = (SSLServerSocket) tlsContext.getServerSocketFactory().createServerSocket()) {
            listener = server;
            if (stopped) return;
            server.setReuseAddress(true);
            server.setEnabledProtocols(new String[]{"TLSv1.2"});
            server.bind(new InetSocketAddress(PORT), 4);
            while (!stopped) {
                try (var socket = (SSLSocket) server.accept()) {
                    if (!isLanPeer(expected, key, socket.getInetAddress())) continue;
                    lanClient = socket;
                    if (stopped) return;
                    serveAvailable(socket, key, density, identity);
                } finally { lanClient = null; }
            }
        }
    }

    private void hostRelay(String key, int density, KeyStore.PrivateKeyEntry identity, SSLContext tlsContext,
                           RelayRoute route) throws Exception {
        String local = Transport.hex(Transport.hash(Transport.publicKey(identity)));
        while (!stopped) {
            try (var plain = route.connectLobby(5000, candidate -> {
                relayClient = candidate;
                relayWaiting.set(candidate);
                if (stopped) throw new IOException("화면 공유가 종료되었습니다.");
            })) {
                Socket match;
                try {
                    match = route.waitForPeer(plain, local, key, 50_000);
                } finally { relayWaiting.compareAndSet(plain, null); }
                try (Socket paired = match) {
                    if (paired != null) {
                        relayClient = paired;
                        if (stopped) return;
                        try (var socket = (SSLSocket) tlsContext.getSocketFactory()
                                .createSocket(paired, Transport.relayTlsHost(route.host()), route.port(), true)) {
                            serveAvailable(socket, key, density, identity);
                        }
                        continue;
                    }
                }
            } catch (IOException problem) {
                if (stopped) return;
                Log.i("FW3Host", "Relay connection: " + problem.getMessage());
            } finally {
                relayWaiting.set(null);
                relayClient = null;
            }
            if (!stopped) Thread.sleep(500);
        }
    }

    private static boolean isLanPeer(InetAddress expected, String key, InetAddress address) {
        var service = DeviceService.current;
        var peers = service == null ? null : service.peers;
        if (peers != null && peers.belongsToDirectOwner(key, address)) return true;
        if (expected != null) return expected.equals(address);
        return peers != null && peers.belongsToLan(address);
    }

    private void serveAvailable(SSLSocket socket, String key, int density, KeyStore.PrivateKeyEntry identity)
            throws Exception {
        if (!screenSession.tryLock()) return;
        try {
            if (!stopped) serve(socket, key, density, identity);
        } finally {
            screenSession.unlock();
        }
    }

    private void serve(SSLSocket socket, String key, int density, KeyStore.PrivateKeyEntry identity)
            throws Exception {
        var transport = new Transport(identity);
        int[] requested;
        try {
            transport.acceptHostSocket(socket);
            requested = authenticate(transport, key);
        } catch (IOException rejected) {
            if (!stopped) Log.i("FW3Host", "Remote negotiation: " + rejected.getMessage());
            return;
        }
        if (requested[2] == 0) {
            status(transport, "안드로이드 화면 공유는 H.264로 접속하세요.");
            return;
        }
        try { stream(transport, socket, requested, density); }
        catch (Exception problem) {
            if (!stopped && !socket.isClosed()) {
                try { status(transport, "안드로이드 화면을 열 수 없습니다."); }
                catch (IOException ignored) {}
                Log.i("FW3Host", "Video stream failed: " + problem.getMessage());
            }
        }
        if (!stopped) {
            Log.i("FW3Host", "Waiting for reconnect");
            updateNotification("화면 공유 중 · 등록한 PC의 재접속 대기 중");
        }
    }

    private void send(Transport transport, int type, byte[] payload) throws IOException {
        synchronized (output) { sendMessage(transport, type, payload); }
    }

    private void status(Transport transport, String message) throws IOException {
        send(transport, STATUS, message.getBytes(StandardCharsets.UTF_8));
    }

    private void stream(Transport transport, SSLSocket socket, int[] mode, int density) throws Exception {
        int requestedWidth = mode[0], requestedHeight = mode[1];
        if (requestedWidth < 320 || requestedHeight < 200 || requestedWidth > 3840 || requestedHeight > 2160)
            throw new IOException("지원하지 않는 PC 창 해상도입니다.");
        int actualWidth = screenWidth, actualHeight = screenHeight;
        double scale = Math.min(1, Math.min(requestedWidth / (double) actualWidth, requestedHeight / (double) actualHeight));
        scale = Math.min(scale, 1920.0 / Math.max(actualWidth, actualHeight));
        int width = ((int)(actualWidth * scale)) & ~1, height = ((int)(actualHeight * scale)) & ~1;
        if (width < 320 || height < 200) throw new IOException("영상 크기가 너무 작습니다.");
        var encoder = MediaCodec.createEncoderByType(MediaFormat.MIMETYPE_VIDEO_AVC);
        var ending = new AtomicBoolean();
        Surface surface = null;
        Thread reader = null;
        boolean started = false, attached = false;
        try {
            var format = MediaFormat.createVideoFormat(MediaFormat.MIMETYPE_VIDEO_AVC, width, height);
            format.setInteger(MediaFormat.KEY_COLOR_FORMAT, MediaCodecInfo.CodecCapabilities.COLOR_FormatSurface);
            format.setInteger(MediaFormat.KEY_BIT_RATE, bitrate(64, width, height));
            format.setInteger(MediaFormat.KEY_FRAME_RATE, 60);
            format.setInteger(MediaFormat.KEY_I_FRAME_INTERVAL, 2);
            // A still screen may only produce one frame. Give buffered decoders a follow-up sample.
            format.setLong(MediaFormat.KEY_REPEAT_PREVIOUS_FRAME_AFTER, 250_000L);
            encoder.configure(format, null, null, MediaCodec.CONFIGURE_FLAG_ENCODE);
            surface = encoder.createInputSurface();
            encoder.start();
            started = true;
            send(transport, READY, new byte[]{(byte) width, (byte)(width >> 8), (byte) height, (byte)(height >> 8)});
            if (mode[3] != 0) {
                var initial = receiveMessage(transport);
                if (initial[0] != RATE) throw new IOException("PC의 초기 비트레이트 설정을 받지 못했습니다.");
                changeRate(encoder, initial[1], width, height);
                send(transport, RATE, new byte[]{initial[1]});
            }
            if (display == null) {
                display = projection.createVirtualDisplay("FW3 Transfer", width, height, density,
                    DisplayManager.VIRTUAL_DISPLAY_FLAG_AUTO_MIRROR, surface, null, main);
                if (display == null) throw new IOException("화면 공유를 시작하지 못했습니다.");
            } else {
                display.resize(width, height, density);
                display.setSurface(surface);
            }
            attached = true;
            socket.setSoTimeout(20000);
            updateNotification("등록한 PC에 이 기기의 화면을 공유하는 중");
            Log.i("FW3Host", "Authenticated H.264 session: " + width + "x" + height);
            reader = new Thread(() -> readInput(transport, socket, mode, encoder, width, height, ending),
                "FW3 Android remote input");
            reader.start();
            encode(transport, socket, encoder, mode[4] != 0);
        } finally {
            ending.set(true);
            close(socket);
            try {
                if (reader != null) reader.join(1500);
            } finally {
                try {
                    if (attached) display.setSurface(null);
                } finally {
                    try {
                        if (surface != null) surface.release();
                    } finally {
                        synchronized (encoder) {
                            try { if (started) encoder.stop(); }
                            finally { encoder.release(); }
                        }
                    }
                }
            }
        }
    }

    private static int bitrate(int preset, int width, int height) {
        return Math.max(2_000_000, (int)(preset * 1_000_000L * width * height / (3840L * 2160)));
    }

    private static void changeRate(MediaCodec encoder, byte selected, int width, int height) {
        var rate = new Bundle();
        rate.putInt(MediaCodec.PARAMETER_KEY_VIDEO_BITRATE, bitrate(Byte.toUnsignedInt(selected), width, height));
        encoder.setParameters(rate);
    }

    private void readInput(Transport transport, Socket socket, int[] mode, MediaCodec encoder, int width, int height,
                           AtomicBoolean ending) {
        var input = new RemoteInput.Session();
        try {
            while (!stopped && !ending.get()) {
                var message = receiveMessage(transport);
                if (stopped || ending.get()) return;
                switch (message[0]) {
                    case RATE:
                        synchronized (encoder) {
                            if (stopped || ending.get()) return;
                            changeRate(encoder, message[1], width, height);
                        }
                        send(transport, RATE, new byte[]{message[1]});
                        break;
                    case AUDIO: send(transport, AUDIO_STATUS, new byte[]{2}); break;
                    case CODEC: send(transport, CODEC, new byte[]{1}); break;
                    default: input.accept(message, mode[0], mode[1], width, height, screenWidth, screenHeight);
                }
            }
        } catch (Exception ignored) {
            close(socket);
        } finally { input.close(); }
    }

    private void encode(Transport transport, Socket socket, MediaCodec encoder, boolean timed) throws IOException {
        var info = new MediaCodec.BufferInfo();
        byte[] config = EMPTY;
        boolean first = true;
        int sequence = 0;
        long nextKeepAlive = SystemClock.elapsedRealtime() + 2000;
        while (!stopped && !socket.isClosed()) {
            int index = encoder.dequeueOutputBuffer(info, 20000);
            if (index == MediaCodec.INFO_OUTPUT_FORMAT_CHANGED) {
                var format = encoder.getOutputFormat();
                var pair = new ByteArrayOutputStream();
                for (String key : new String[]{"csd-0", "csd-1"}) {
                    ByteBuffer bytes = format.getByteBuffer(key);
                    if (bytes != null) {
                        byte[] part = new byte[bytes.remaining()];
                        bytes.get(part);
                        pair.write(part, 0, part.length);
                    }
                }
                config = pair.toByteArray();
            }
            if (index < 0) {
                long now = SystemClock.elapsedRealtime();
                if (now >= nextKeepAlive) {
                    send(transport, 9, EMPTY);
                    nextKeepAlive = now + 2000;
                }
                continue;
            }
            byte[] frame = null;
            try {
                if (info.size < 1 || info.size > 8 * 1024 * 1024) continue;
                var buffer = encoder.getOutputBuffer(index);
                if (buffer == null) continue;
                buffer.position(info.offset).limit(info.offset + info.size);
                int headers = (info.flags & MediaCodec.BUFFER_FLAG_KEY_FRAME) != 0 ? config.length : 0;
                frame = headers != 0 ? Arrays.copyOf(config, headers + info.size) : new byte[info.size];
                buffer.get(frame, headers, info.size);
                if ((info.flags & MediaCodec.BUFFER_FLAG_CODEC_CONFIG) != 0) {
                    config = frame;
                    frame = null;
                }
            } finally { encoder.releaseOutputBuffer(index, false); }
            if (frame != null) {
                if (timed) {
                    synchronized (output) { sendTimedFrame(transport, frame, ++sequence, info.presentationTimeUs); }
                } else send(transport, FRAME, frame);
                nextKeepAlive = SystemClock.elapsedRealtime() + 2000;
                if (first) {
                    first = false;
                    Log.i("FW3Host", "Sent first Android video frame");
                }
            }
        }
    }

    private static void close(java.io.Closeable socket) {
        try { if (socket != null) socket.close(); } catch (IOException ignored) {}
    }

    static void reconnectRelayWait() {
        var host = relayHost;
        if (host != null) close(host.relayWaiting.getAndSet(null));
    }

    @Override public void onDestroy() {
        stopped = true;
        running = false;
        if (relayHost == this) relayHost = null;
        publishState();
        close(listener);
        final Socket lan = lanClient, relay = relayClient;
        if (lan != null || relay != null) new Thread(() -> {
            close(lan);
            close(relay);
        }, "FW3 host close").start();
        try {
            if (projection != null) {
                try { projection.unregisterCallback(projectionCallback); }
                finally { projection.stop(); }
            }
        } finally { super.onDestroy(); }
    }
}
