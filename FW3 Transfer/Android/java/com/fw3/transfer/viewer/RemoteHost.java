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
import android.os.HandlerThread;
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
import java.net.ServerSocket;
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
import javax.net.ssl.SSLSocket;
import javax.net.ssl.X509ExtendedKeyManager;

public final class RemoteHost extends Service {
    private static final int PORT = 47640;
    private static final String CHANNEL = "fw3_screen_share";
    static final String STOP = "com.fw3.transfer.viewer.STOP_SCREEN_SHARE";
    static final String STATE_CHANGED = "com.fw3.transfer.viewer.SCREEN_SHARE_CHANGED";
    private static final int READY = 1, STATUS = 10, RATE = 16, INPUT_STATUS = 20;
    private static final int CAPABILITY_INPUT_STATUS = 1 << 4, CAPABILITY_VIDEO_DATAGRAM = 1 << 6;
    private static final int MAX_FRAME_BYTES = 8 * 1024 * 1024;
    private static final byte[] EMPTY = new byte[0];
    static volatile boolean running;
    private static volatile RemoteHost relayHost;

    private native static int[] authenticate(Transport transport, String key) throws IOException;
    private native static void sendMessage(Transport transport, int type, byte[] payload) throws IOException;
    private native static int timedFramePrefixSize();
    private native static void prepareTimedFrame(byte[] packet, int length, int sequence, long captureElapsed,
                                                  long queueMicros, long previousSendMicros)
            throws IOException;
    private native static void receiveMessage(Transport transport, byte[] message) throws IOException;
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
    private volatile ServerSocket listener;
    private volatile Socket lanClient, relayClient;
    private final AtomicReference<Socket> relayWaiting = new AtomicReference<>();
    private final AtomicReference<RemoteInput.Session> activeInput = new AtomicReference<>();
    private volatile boolean stopped;
    private MediaProjection projection;
    // Shared by sequential sessions for the lifetime of the approved projection.
    private final Object captureLock = new Object();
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
            try { releaseDisplay(); }
            finally { stopSelf(); }
        }
    }

    private void hostLan(InetAddress expected, String key, int density, KeyStore.PrivateKeyEntry identity,
                         SSLContext tlsContext) throws Exception {
        try (var server = new ServerSocket()) {
            listener = server;
            if (stopped) return;
            server.setReuseAddress(true);
            server.bind(new InetSocketAddress(PORT), 4);
            while (!stopped) {
                try (var plain = server.accept()) {
                    if (!isLanPeer(expected, key, plain.getInetAddress())) continue;
                    lanClient = plain;
                    if (stopped) return;
                    try (var socket = (SSLSocket) tlsContext.getSocketFactory().createSocket(
                            plain, plain.getInetAddress().getHostAddress(), plain.getPort(), true)) {
                        serveAvailable(socket, plain, key, density, identity);
                    }
                } catch (IOException error) {
                    if (!stopped) Log.i("FW3Host", "LAN screen connection: " + error.getMessage());
                } finally { lanClient = null; }
            }
        } finally { listener = null; }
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
                            serveAvailable(socket, paired, key, density, identity);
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

    private void serveAvailable(SSLSocket socket, Socket plain, String key, int density, KeyStore.PrivateKeyEntry identity) {
        if (!screenSession.tryLock()) return;
        try {
            if (!stopped) serve(socket, plain, key, density, identity);
        } catch (Exception error) {
            if (!stopped) Log.i("FW3Host", "Remote screen connection: " + error.getMessage());
        } finally {
            screenSession.unlock();
        }
    }

    private void serve(SSLSocket socket, Socket plain, String key, int density, KeyStore.PrivateKeyEntry identity)
            throws Exception {
        var transport = new Transport(identity);
        int[] requested;
        try {
            transport.acceptHostSocket(socket, plain);
            requested = authenticate(transport, key);
        } catch (IOException rejected) {
            if (!stopped) Log.i("FW3Host", "Remote negotiation: " + rejected.getMessage());
            return;
        }
        try { stream(transport, socket, plain, requested[0], requested[1], density, requested[2], requested[3]); }
        catch (Exception problem) {
            if (!stopped) {
                if (!plain.isClosed()) reportScreenFailure(transport);
                Log.i("FW3Host", "Video stream failed: " + problem.getMessage());
            }
        } finally { transport.close(); }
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

    private void reportScreenFailure(Transport transport) {
        try { status(transport, "안드로이드 화면을 열 수 없습니다."); }
        catch (IOException ignored) {}
    }

    private void attachDisplay(Surface surface, int width, int height, int density) throws IOException {
        synchronized (captureLock) {
            if (stopped) throw new IOException("화면 공유가 종료되었습니다.");
            if (display == null) {
                display = projection.createVirtualDisplay("FW3 Transfer", width, height, density,
                    DisplayManager.VIRTUAL_DISPLAY_FLAG_AUTO_MIRROR, surface, null, main);
                if (display == null) throw new IOException("화면 공유를 시작하지 못했습니다.");
            } else {
                display.resize(width, height, density);
                display.setSurface(surface);
            }
        }
    }

    private void detachDisplay() {
        synchronized (captureLock) {
            if (stopped) releaseDisplay();
            else if (display != null) display.setSurface(null);
        }
    }

    private void releaseDisplay() {
        synchronized (captureLock) {
            var previous = display;
            display = null;
            if (previous != null) {
                try { previous.release(); }
                catch (RuntimeException unavailable) { Log.w("FW3Host", "Could not release the virtual display", unavailable); }
            }
        }
    }

    private void stream(Transport transport, SSLSocket socket, Socket plain, int requestedWidth, int requestedHeight,
                        int density, int fps, int capabilities)
            throws Exception {
        if (requestedWidth < 320 || requestedHeight < 200 || requestedWidth > 3840 || requestedHeight > 2160)
            throw new IOException("지원하지 않는 PC 창 해상도입니다.");
        int actualWidth = screenWidth, actualHeight = screenHeight;
        double scale = Math.min(1, Math.min(requestedWidth / (double) actualWidth, requestedHeight / (double) actualHeight));
        scale = Math.min(scale, 1920.0 / Math.max(actualWidth, actualHeight));
        int width = ((int)(actualWidth * scale)) & ~1, height = ((int)(actualHeight * scale)) & ~1;
        if (width < 320 || height < 200) throw new IOException("영상 크기가 너무 작습니다.");
        send(transport, READY, new byte[]{(byte) width, (byte)(width >> 8), (byte) height, (byte)(height >> 8)});
        if ((capabilities & CAPABILITY_VIDEO_DATAGRAM) != 0) transport.configureVideoHost(plain != relayClient);
        var message = new byte[5];
        receiveMessage(transport, message);
        int initialRate = requestedRate(message);
        var ending = new AtomicBoolean();
        var input = new RemoteInput.Session();
        var callbacks = new HandlerThread("FW3 encoder callbacks");
        var events = transport.encoderEvents();
        Runnable inputChanged = events::signal;
        var encoder = MediaCodec.createEncoderByType(MediaFormat.MIMETYPE_VIDEO_AVC);
        Surface surface = null;
        Thread reader = null;
        boolean started = false, attached = false;
        activeInput.set(input);
        try {
            if (stopped) throw new IOException("화면 공유가 종료되었습니다.");
            var format = MediaFormat.createVideoFormat(MediaFormat.MIMETYPE_VIDEO_AVC, width, height);
            format.setInteger(MediaFormat.KEY_COLOR_FORMAT, MediaCodecInfo.CodecCapabilities.COLOR_FormatSurface);
            format.setInteger(MediaFormat.KEY_BIT_RATE, bitrate(initialRate, width, height));
            format.setInteger(MediaFormat.KEY_FRAME_RATE, fps);
            format.setFloat(MediaFormat.KEY_MAX_FPS_TO_ENCODER, fps);
            format.setInteger(MediaFormat.KEY_I_FRAME_INTERVAL, 2);
            // A still screen may only produce one frame. Give buffered decoders a follow-up sample.
            format.setLong(MediaFormat.KEY_REPEAT_PREVIOUS_FRAME_AFTER, 250_000L);
            callbacks.start();
            encoder.setCallback(new MediaCodec.Callback() {
                @Override public void onInputBufferAvailable(MediaCodec codec, int index) {
                    // The virtual display writes to the input surface.
                }
                @Override public void onOutputFormatChanged(MediaCodec codec, MediaFormat changed) {
                    events.offer(MediaCodec.INFO_OUTPUT_FORMAT_CHANGED, 0, 0, 0, 0, changed);
                }
                @Override public void onOutputBufferAvailable(MediaCodec codec, int index, MediaCodec.BufferInfo info) {
                    events.offer(index, info.offset, info.size, info.presentationTimeUs, info.flags, null);
                }
                @Override public void onError(MediaCodec codec, MediaCodec.CodecException error) {
                    events.fail(error);
                }
            }, new Handler(callbacks.getLooper()));
            encoder.configure(format, null, null, MediaCodec.CONFIGURE_FLAG_ENCODE);
            surface = encoder.createInputSurface();
            encoder.start();
            started = true;
            attached = true;
            attachDisplay(surface, width, height, density);
            send(transport, RATE, new byte[]{(byte) initialRate});
            socket.setSoTimeout(20000);
            updateNotification("등록한 PC에 이 기기의 화면을 공유하는 중");
            Log.i("FW3Host", "Authenticated H.264 session: " + width + "x" + height);
            reader = new Thread(() -> {
                try {
                    readInput(transport, plain, input, encoder, requestedWidth, requestedHeight,
                              width, height, initialRate, ending, message);
                } finally { events.close(); }
            }, "FW3 Android remote input");
            reader.start();
            boolean reportInput = (capabilities & CAPABILITY_INPUT_STATUS) != 0;
            if (reportInput) RemoteInput.connectionListener.set(inputChanged);
            encode(transport, plain, encoder, events, reportInput);
        } catch (Exception problem) {
            if (!stopped && reader == null && !plain.isClosed()) reportScreenFailure(transport);
            throw problem;
        } finally {
            ending.set(true);
            RemoteInput.connectionListener.compareAndSet(inputChanged, null);
            events.close();
            input.close();
            activeInput.compareAndSet(input, null);
            close(plain);
            try {
                if (attached) detachDisplay();
            } finally {
                try {
                    if (reader != null) reader.join(1500);
                } finally {
                    try {
                        if (surface != null) surface.release();
                    } finally {
                        synchronized (encoder) {
                            try { if (started) encoder.stop(); }
                            finally {
                                try { encoder.release(); }
                                finally { callbacks.quit(); }
                            }
                        }
                    }
                }
            }
        }
    }

    private static int bitrate(int preset, int width, int height) {
        return Math.max(2_000_000, (int)(preset * 1_000_000L * width * height / (3840L * 2160)));
    }

    private static int requestedRate(byte[] message) throws IOException {
        if (message[0] == RATE) {
            int rate = Byte.toUnsignedInt(message[1]);
            if (rate == 32 || rate == 48 || rate == 64 || rate == 72 || rate == 80) return rate;
        }
        throw new IOException("지원하지 않는 영상 비트레이트입니다.");
    }

    private void readInput(Transport transport, Socket plain, RemoteInput.Session input, MediaCodec encoder,
                           int requestedWidth, int requestedHeight, int width, int height, int activeRate,
                           AtomicBoolean ending, byte[] message) {
        try {
            while (!stopped && !ending.get()) {
                receiveMessage(transport, message);
                if (stopped || ending.get()) return;
                switch (message[0]) {
                    case RATE:
                        int selected = requestedRate(message);
                        synchronized (encoder) {
                            if (stopped || ending.get()) return;
                            if (selected != activeRate) {
                                var parameters = new Bundle();
                                parameters.putInt(MediaCodec.PARAMETER_KEY_VIDEO_BITRATE, bitrate(selected, width, height));
                                try {
                                    encoder.setParameters(parameters);
                                    activeRate = selected;
                                } catch (IllegalArgumentException | IllegalStateException rejected) {
                                    Log.i("FW3Host", "Video bitrate change not accepted", rejected);
                                }
                            }
                        }
                        send(transport, RATE, new byte[]{(byte) activeRate});
                        break;
                    default: input.accept(message, requestedWidth, requestedHeight, width, height, screenWidth, screenHeight);
                }
            }
        } catch (Exception ignored) {
            close(plain);
        } finally { input.close(); }
    }

    private static final class AvcParameters {
        private byte[] sps = EMPTY, pps = EMPTY;

        void update(ByteBuffer data) {
            if (data == null) return;
            var sequence = new ByteArrayOutputStream();
            var picture = new ByteArrayOutputStream();
            for (int start = startCode(data, data.position()); start < data.limit();) {
                int header = start + (data.get(start + 2) == 1 ? 3 : 4);
                if (header >= data.limit()) break;
                int next = startCode(data, header + 1);
                if (next > header + 1) {
                    var target = switch (data.get(header) & 31) {
                        case 7 -> sequence;
                        case 8 -> picture;
                        default -> null;
                    };
                    if (target != null) {
                        target.write(0);
                        target.write(0);
                        target.write(0);
                        target.write(1);
                        for (int index = header; index < next; ++index) target.write(data.get(index));
                    }
                }
                start = next;
            }
            if (sequence.size() > 0) sps = sequence.toByteArray();
            if (picture.size() > 0) pps = picture.toByteArray();
        }

        private static int startCode(ByteBuffer data, int from) {
            int limit = data.limit();
            for (int index = from; index + 2 < limit; ++index) {
                if (data.get(index) == 0 && data.get(index + 1) == 0 && (data.get(index + 2) == 1 ||
                    (data.get(index + 2) == 0 && index + 3 < limit && data.get(index + 3) == 1))) return index;
            }
            return limit;
        }

        int length() { return sps.length + pps.length; }

        void copyTo(byte[] packet, int offset) {
            System.arraycopy(sps, 0, packet, offset, sps.length);
            System.arraycopy(pps, 0, packet, offset + sps.length, pps.length);
        }
    }

    private void encode(Transport transport, Socket plain, MediaCodec encoder, EncoderEvents<MediaFormat> events,
                        boolean reportInput) throws Exception {
        var info = new EncoderEvents.Event<MediaFormat>();
        var config = new AvcParameters();
        byte[] packet = EMPTY;
        final int prefix = timedFramePrefixSize();
        boolean first = true;
        int sequence = 0;
        long firstFramePts = 0;
        long previousSendMicros = 0;
        long nextKeepAlive = SystemClock.elapsedRealtime() + 2000;
        int reportedInput = -1;
        while (!stopped && !plain.isClosed()) {
            if (reportInput) {
                int input = RemoteInput.isConnected() ? 0 : 3;
                if (input != reportedInput) {
                    send(transport, INPUT_STATUS, new byte[]{(byte)input});
                    reportedInput = input;
                }
            }
            if (transport.videoNeedsKeyFrame()) {
                var request = new android.os.Bundle();
                request.putInt(MediaCodec.PARAMETER_KEY_REQUEST_SYNC_FRAME, 0);
                encoder.setParameters(request);
            }
            long now = SystemClock.elapsedRealtime();
            if (now >= nextKeepAlive) {
                transport.videoCheckpoint();
                send(transport, 9, EMPTY);
                nextKeepAlive = now + 2000;
            }
            if (!events.next(info, nextKeepAlive - SystemClock.elapsedRealtime())) continue;
            int index = info.index;
            if (stopped || plain.isClosed()) {
                if (index >= 0) encoder.releaseOutputBuffer(index, false);
                return;
            }
            if (index == MediaCodec.INFO_OUTPUT_FORMAT_CHANGED) {
                var format = info.format;
                config.update(format.getByteBuffer("csd-0"));
                config.update(format.getByteBuffer("csd-1"));
            }
            if (index < 0) continue;
            long outputReady = info.readyAt;
            int length = 0;
            try {
                if ((info.flags & MediaCodec.BUFFER_FLAG_END_OF_STREAM) != 0)
                    throw new IOException("화면 인코더가 영상 출력을 종료했습니다.");
                if (info.size < 1 || info.size > MAX_FRAME_BYTES) continue;
                var buffer = encoder.getOutputBuffer(index);
                if (buffer == null) continue;
                buffer.position(info.offset).limit(info.offset + info.size);
                if ((info.flags & MediaCodec.BUFFER_FLAG_CODEC_CONFIG) != 0) {
                    config.update(buffer);
                } else {
                    int headers = (info.flags & MediaCodec.BUFFER_FLAG_KEY_FRAME) != 0 ? config.length() : 0;
                    if (headers > MAX_FRAME_BYTES - info.size) throw new IOException("영상 프레임이 너무 큽니다.");
                    length = prefix + headers + info.size;
                    if (packet.length < length)
                        packet = new byte[Math.max(length, Math.min(prefix + MAX_FRAME_BYTES, packet.length * 2))];
                    if (headers != 0) config.copyTo(packet, prefix);
                    buffer.get(packet, prefix + headers, info.size);
                }
            } finally { encoder.releaseOutputBuffer(index, false); }
            if (length != 0) {
                if (first) firstFramePts = info.presentationTimeUs;
                final long captureElapsed = Math.max(0, info.presentationTimeUs - firstFramePts);
                long sending = System.nanoTime();
                prepareTimedFrame(packet, length, ++sequence, captureElapsed,
                    (sending - outputReady) / 1000, previousSendMicros);
                if (!transport.sendVideoDatagram(packet, length,
                        (info.flags & MediaCodec.BUFFER_FLAG_KEY_FRAME) != 0)) {
                    synchronized (output) { transport.write(packet, length); }
                    nextKeepAlive = SystemClock.elapsedRealtime() + 2000;
                }
                previousSendMicros = (System.nanoTime() - sending) / 1000;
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
        var input = activeInput.getAndSet(null);
        if (input != null) input.close();
        running = false;
        if (relayHost == this) relayHost = null;
        publishState();
        close(listener);
        final Socket lan = lanClient, relay = relayClient;
        if (lan != null || relay != null) new Thread(() -> {
            close(lan);
            close(relay);
        }, "FW3 host close").start();
        var capture = projection;
        if (capture != null) new Thread(() -> {
            releaseDisplay();
            try {
                try { capture.unregisterCallback(projectionCallback); }
                finally { capture.stop(); }
            } catch (RuntimeException unavailable) {
                Log.w("FW3Host", "Could not stop screen capture", unavailable);
            }
        }, "FW3 screen capture close").start();
        super.onDestroy();
    }
}
