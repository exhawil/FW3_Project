package com.fw3.transfer.viewer;

import android.app.Activity;
import android.app.AlertDialog;
import android.content.BroadcastReceiver;
import android.content.ClipData;
import android.content.ClipboardManager;
import android.content.Context;
import android.content.Intent;
import android.content.IntentFilter;
import android.graphics.Canvas;
import android.graphics.Color;
import android.graphics.Paint;
import android.graphics.Path;
import android.hardware.input.InputManager;
import android.media.AudioManager;
import android.media.projection.MediaProjectionConfig;
import android.media.projection.MediaProjectionManager;
import android.net.InetAddresses;
import android.net.Uri;
import android.os.Build;
import android.os.Bundle;
import android.os.SystemClock;
import android.provider.DocumentsContract;
import android.text.InputType;
import android.text.TextUtils;
import android.text.format.Formatter;
import android.view.Gravity;
import android.view.InputDevice;
import android.view.KeyEvent;
import android.view.MotionEvent;
import android.view.Surface;
import android.view.SurfaceHolder;
import android.view.SurfaceView;
import android.view.View;
import android.view.ViewConfiguration;
import android.view.WindowInsets;
import android.view.WindowInsetsController;
import android.view.WindowManager;
import android.widget.ArrayAdapter;
import android.widget.Button;
import android.widget.EditText;
import android.widget.FrameLayout;
import android.widget.LinearLayout;
import android.widget.ImageView;
import android.widget.PopupMenu;
import android.widget.ScrollView;
import android.widget.Spinner;
import android.widget.TextView;
import java.net.InetAddress;
import java.security.KeyStore;
import java.util.ArrayList;
import java.util.List;
import java.util.Locale;
import java.util.concurrent.LinkedBlockingDeque;
import java.util.concurrent.RejectedExecutionException;
import java.util.concurrent.ScheduledThreadPoolExecutor;
import java.util.concurrent.ThreadPoolExecutor;
import java.util.concurrent.TimeUnit;
import java.util.concurrent.atomic.AtomicInteger;
import java.util.function.IntSupplier;

public final class ViewerActivity extends Activity implements SurfaceHolder.Callback {
    static { System.loadLibrary("fw3viewer"); }
    private native String runViewer(Transport transport, Surface surface, String key, int rate,
                                    int width, int height, int displayScale, boolean singleDisplay, String gameId)
        throws Transport.RouteUnavailable;
    private native byte[] fetchGameCatalog(Transport transport, String key) throws java.io.IOException;
    private native String runController(Transport transport, String key);
    private static native byte[] makeInputPacket(int action, int x, int y, int videoWidth, int videoHeight,
                                                 int targetWidth, int targetHeight, int wheelDelta);
    private static native long createTouchInput();
    private static native void destroyTouchInput(long input);
    private static native void centerTouchInput(long input);
    private static native long updateTouchInput(long input, int action, int fingers, float x, float y,
                                                float secondX, float secondY, int width, int height,
                                                float slop, boolean mouse, long time);

    private FrameLayout root, videoArea;
    private LinearLayout form, peerSettings, deviceRows;
    private ScrollView homeScreen, settingsScreen;
    private EditText addressInput, hostKeyInput, deviceNameInput;
    private TextView hint, settingsHint, folderSummary, relayHint;
    private TextView directQualityBadge;
    private TextView remoteInputNotice;
    private android.window.OnBackInvokedCallback settingsBack, viewerBack;
    private SurfaceView video;
    private RemoteCursor cursor;
    private Button inputOption, loginKeyboard;
    private AlertDialog remoteMenu;
    private Spinner rateInput;
    private static final int[] RATES = {32, 48, 64, 72, 80};
    private static final int[] RELAY_RETRY_MS = {750, 1500, 3000, 6000, 8000, 10000};
    private static final byte MEDIA_KEY = 18;
    private static final byte MOUSE_BUTTON = 5, MOUSE_WHEEL = 6, KEY = 7;
    private static final int[] MOUSE_BUTTONS = { MotionEvent.BUTTON_PRIMARY, MotionEvent.BUTTON_SECONDARY,
        MotionEvent.BUTTON_TERTIARY, MotionEvent.BUTTON_BACK, MotionEvent.BUTTON_FORWARD };
    private static final byte AUDIO_CONTROL = 13;
    private static final byte LINUX_TEXT = 28;
    private static final int REMOTE_LOGIN_PORT = 47648;
    private static final byte VIDEO_RATE = 16;
    private static final int GAME_RATE_20 = 80, GAME_RATE_40 = 160;
    private static final int GAME_PORT = 47645;
    private static final int LOCAL_APP_PORT = 47646;
    private FileTransfer fileTransfer;
    private static final int PICK_FILE = 21, SHARE_SCREEN = 22, PICK_FOLDER = 23, PICK_SEND_FOLDER = 24;
    private static final int OPEN_DEVICE_FILE = 25, SAVE_DEVICE_FILE = 26, OPEN_RELAY_FILE = 27;
    private static final int NOTIFICATION_PERMISSION = 28;
    private static final int WIFI_DIRECT_PERMISSION = 29;
    private static final String WIFI_DIRECT_PERMISSION_ASKED = "wifiDirectPermissionAsked";
    private WifiDirectLink wifiDirect;
    private boolean preparingDirect;
    private String wifiDirectKey = "";
    private WifiDirectLink.Route wifiDirectRoute;
    private java.util.Set<String> wifiDirectAvailable = java.util.Set.of();
    private static final String NOTIFICATION_PERMISSION_ANSWERED = "fileNotificationPermissionAnswered";
    private boolean askingNotificationPermission;
    private Button shareScreen;
    private TransferControls outgoingControls, incomingControls;
    private static final int INCOMING_TRANSFER = 1, OUTGOING_TRANSFER = 2;
    private final AtomicInteger transferUiUpdates = new AtomicInteger();
    private String shareHost, shareKey, pendingFileKey;
    private RelayRoute shareRoute;
    private TextView emptyDevices;
    private final BroadcastReceiver shareState = new BroadcastReceiver() {
        @Override public void onReceive(Context context, Intent intent) {
            if (RemoteHost.STATE_CHANGED.equals(intent.getAction())) updateShareButton();
            else updateDeviceState();
        }
    };
    private volatile KeyStore.PrivateKeyEntry identity;
    private volatile boolean destroying;
    private int remoteWidth = 1920, remoteHeight = 1080, remoteScale;
    private MobileDisplay activeMobileDisplay;
    private Transport active;
    private Session sender;
    private GamepadInput gamepad;
    private final Runnable repeatGamepad = new Runnable() {
        @Override public void run() {
            if (gamepad == null) return;
            gamepad.refresh();
            root.postDelayed(this, 250);
        }
    };
    private final InputManager.InputDeviceListener controllerDevices = new InputManager.InputDeviceListener() {
        @Override public void onInputDeviceAdded(int deviceId) {}
        @Override public void onInputDeviceChanged(int deviceId) { onInputDeviceRemoved(deviceId); }
        @Override public void onInputDeviceRemoved(int deviceId) {
            if (gamepad != null) gamepad.removed(deviceId);
        }
    };
    private Request request;
    private MediaRemotePanel mediaPanel;
    private ScrollView mediaScreen;
    private Session mediaSession;
    private String mediaHost;
    private boolean mediaReady;
    private android.window.OnBackInvokedCallback mediaBack;
    private String restorePeer;
    private volatile boolean foreground;
    private boolean resumable;
    private int retries;
    private long retryAfter;
    private boolean streaming, virtualMouse, fullScreen, remoteAudioSupported, remoteAudioEnabled;
    private final Runnable startVideoRetry = this::startOnSurface;
    private final Runnable applyDisplayChange = this::reconnectForDisplayChange;
    private final Runnable resetStableRetries = () -> { if (streaming) retries = 0; };
    private int directRoundTripMs = -1;
    private volatile int videoBufferMs = 50;
    private boolean timedPlayback;
    private int activeGameRate;
    private boolean gameRatePending;
    private GameBrowser gameBrowser;
    private long touchInput;
    private int pointer = -1, touchSlop;
    private int mouseButtons;
    private final int[] videoLocation = new int[2];
    private float touchX, touchY, secondX, secondY;
    private final Runnable hold = () -> applyTouch(TOUCH_HOLD, 1, SystemClock.uptimeMillis());
    private static final int TOUCH_HOLD = 7, INPUT_MOVE = 1, INPUT_RELEASE = 4, INPUT_KEEP_ALIVE = 5,
        INPUT_MENU = 7, INPUT_WHEEL = 8;
    private static final String INPUT_MODE = "remoteVirtualMouse", FULL_SCREEN = "remoteFullScreen",
        REMOTE_AUDIO = "remoteAudio", VIDEO_BUFFER = "videoBufferMs";
    private static final String[] INPUT_LABELS = {"직접 터치", "가상 마우스"};
    private final ThreadLocal<Transport> workerSession = new ThreadLocal<>();

    private record Request(InetAddress address, int port, String key, int rate, RelayRoute relay,
                           int displayScale, boolean lighter, boolean singleDisplay, String gameId, boolean fitGameDisplay,
                           WifiDirectLink.Route direct, java.net.Inet6Address directLinkLocal) {}
    private record MobileDisplay(int width, int height, int scale) {}

    private static final class Session implements AutoCloseable {
        final Transport transport;
        private final LinkedBlockingDeque<Runnable> writeQueue = new LinkedBlockingDeque<>(128);
        final ThreadPoolExecutor writes = new ThreadPoolExecutor(1, 1, 0, TimeUnit.MILLISECONDS, writeQueue);
        final ScheduledThreadPoolExecutor keepAlive = new ScheduledThreadPoolExecutor(1);
        private PacketWrite pendingInput;
        private long inputGeneration;
        private volatile boolean closed;
        private boolean keepAliveStarted;
        Session(Transport transport) { this.transport = transport; }
        private static void clearTextPacket(byte[] packet) {
            if (packet.length != 0 && packet[0] == LINUX_TEXT) java.util.Arrays.fill(packet, (byte)0);
        }
        private void write(byte[] packet) {
            try { if (!closed) transport.write(packet, packet.length); }
            catch (Exception failure) { close(); }
            finally { clearTextPacket(packet); }
        }

        private final class PacketWrite implements Runnable {
            final boolean gamepad, input;
            final long generation = inputGeneration;
            byte[] packet;
            PacketWrite(byte[] packet, boolean gamepad, boolean input) {
                this.packet = packet;
                this.gamepad = gamepad;
                this.input = input;
            }
            @Override public void run() {
                byte[] latest;
                synchronized (Session.this) {
                    if (input && generation != inputGeneration) return;
                    latest = packet;
                    if (pendingInput == this) pendingInput = null;
                }
                write(latest);
            }
        }

        void send(byte[] packet) { send(packet, false, false); }
        void sendTouch(byte[] packet, boolean pointerMove) { send(packet, pointerMove, true); }

        private synchronized void send(byte[] packet, boolean pointerMove, boolean touch) {
            if (closed || packet.length == 0) { clearTextPacket(packet); return; }
            final boolean gamepad = GamepadInput.isReport(packet);
            try {
                if (pointerMove || gamepad) {
                    if (pendingInput != null && pendingInput.gamepad == gamepad &&
                        (!gamepad || GamepadInput.sameButtonsAndTriggers(pendingInput.packet, packet))) {
                        pendingInput.packet = packet;
                        return;
                    }
                    pendingInput = new PacketWrite(packet, gamepad, true);
                    writes.execute(pendingInput);
                } else {
                    pendingInput = null;
                    writes.execute(new PacketWrite(packet, false, touch));
                }
            } catch (RejectedExecutionException full) { clearTextPacket(packet); close(); }
        }

        synchronized void releaseInput(byte[] packet) {
            if (closed) return;
            ++inputGeneration;
            pendingInput = null;
            writeQueue.removeIf(task -> ((PacketWrite) task).input);
            writes.prestartCoreThread();
            if (!writeQueue.offerFirst(new PacketWrite(packet, GamepadInput.isReport(packet), true))) close();
        }
        synchronized void start() {
            if (closed || keepAliveStarted) return;
            keepAliveStarted = true;
            keepAlive.scheduleWithFixedDelay(() -> send(makeInputPacket(INPUT_KEEP_ALIVE, 0, 0, 0, 0, 0, 0, 0)),
                2, 2, TimeUnit.SECONDS);
        }
        @Override public synchronized void close() {
            if (closed) return;
            closed = true;
            pendingInput = null;
            keepAlive.shutdownNow();
            for (var discarded : writes.shutdownNow()) clearTextPacket(((PacketWrite)discarded).packet);
            transport.close();
        }
    }

    @Override public void onCreate(Bundle state) {
        super.onCreate(state);
        getSystemService(InputManager.class).registerInputDeviceListener(controllerDevices,
            new android.os.Handler(getMainLooper()));
        var preferences = getPreferences(MODE_PRIVATE);
        virtualMouse = preferences.getBoolean(INPUT_MODE, false);
        fullScreen = preferences.getBoolean(FULL_SCREEN, false);
        remoteAudioEnabled = preferences.getBoolean(REMOTE_AUDIO, true);
        int buffer = preferences.getInt(VIDEO_BUFFER, 50);
        if (buffer >= 0 && buffer <= 100 && buffer % 25 == 0) videoBufferMs = buffer;
        touchInput = createTouchInput();
        touchSlop = ViewConfiguration.get(this).getScaledTouchSlop();
        restorePeer = state == null ? null : state.getString("restorePeer");
        if (restorePeer == null && preferences.getBoolean("resumeSession", false))
            restorePeer = preferences.getString("hostKey", null);
        if (state != null) {
            pendingFileKey = state.getString("pendingFileKey");
            shareHost = state.getString("shareHost");
            shareKey = state.getString("shareKey");
        }
        root = new FrameLayout(this);
        root.setBackgroundColor(0xff111a1e);
        getWindow().setDecorFitsSystemWindows(false);
        root.setOnApplyWindowInsetsListener((view, insets) -> {
            var safe = insets.getInsets(android.view.WindowInsets.Type.systemBars() |
                android.view.WindowInsets.Type.displayCutout() | android.view.WindowInsets.Type.ime());
            view.setPadding(safe.left, safe.top, safe.right, safe.bottom);
            return insets;
        });
        videoArea = new FrameLayout(this);
        videoArea.setBackgroundColor(Color.BLACK);
        root.addView(videoArea, new FrameLayout.LayoutParams(-1, -1));
        video = new SurfaceView(this);
        videoArea.addView(video, new FrameLayout.LayoutParams(2, 2, Gravity.CENTER));
        cursor = new RemoteCursor();
        videoArea.addView(cursor, new FrameLayout.LayoutParams(2, 2, Gravity.CENTER));
        directQualityBadge = text("", 12);
        directQualityBadge.setTextColor(Color.WHITE);
        directQualityBadge.setBackgroundColor(0xb3213036);
        directQualityBadge.setPadding(dp(8), dp(4), dp(8), dp(4));
        directQualityBadge.setVisibility(View.GONE);
        var qualityLayout = new FrameLayout.LayoutParams(-2, -2, Gravity.BOTTOM | Gravity.END);
        qualityLayout.setMargins(dp(8), 0, dp(8), dp(8));
        videoArea.addView(directQualityBadge, qualityLayout);
        remoteInputNotice = text("", 12);
        remoteInputNotice.setTextColor(Color.WHITE);
        remoteInputNotice.setBackgroundColor(0xe6213036);
        remoteInputNotice.setPadding(dp(10), dp(6), dp(10), dp(6));
        remoteInputNotice.setAccessibilityLiveRegion(View.ACCESSIBILITY_LIVE_REGION_POLITE);
        remoteInputNotice.setVisibility(View.GONE);
        var inputNoticeLayout = new FrameLayout.LayoutParams(-2, -2, Gravity.TOP | Gravity.CENTER_HORIZONTAL);
        inputNoticeLayout.setMargins(dp(8), dp(8), dp(8), 0);
        videoArea.addView(remoteInputNotice, inputNoticeLayout);
        loginKeyboard = button("키보드", this::showLoginKeyboard);
        loginKeyboard.setVisibility(View.GONE);
        var keyboardLayout = new FrameLayout.LayoutParams(-2, dp(48), Gravity.TOP | Gravity.END);
        keyboardLayout.setMargins(dp(8), dp(8), dp(8), 0);
        videoArea.addView(loginKeyboard, keyboardLayout);
        cursor.setVisibility(View.GONE);
        video.getHolder().addCallback(this);
        videoArea.setOnTouchListener((target, event) -> touch(event));
        videoArea.setContentDescription("원격 화면. 네 손가락 터치 또는 뒤로 가기로 메뉴 열기");
        if (Build.VERSION.SDK_INT >= 33) viewerBack = this::showRemoteMenu;
        videoArea.addOnLayoutChangeListener((v,l,t,r,b,ol,ot,or,ob) -> fitVideo());
        videoArea.setVisibility(View.INVISIBLE);

        form = new LinearLayout(this);
        form.setOrientation(LinearLayout.VERTICAL);
        form.setPadding(dp(20), dp(12), dp(20), dp(12));
        homeScreen = page(form);
        LinearLayout header = new LinearLayout(this);
        header.setGravity(Gravity.CENTER_VERTICAL);
        TextView title = text("FW3 Transfer", 23);
        title.setTextColor(0xffa9f1df);
        header.addView(title, new LinearLayout.LayoutParams(0, -2, 1));
        header.addView(iconButton("새로 고침", R.drawable.ic_refresh, this::refreshDevices));
        header.addView(iconButton("설정", R.drawable.ic_connection_settings, () -> showPeerSettings(true)));
        form.addView(header);
        outgoingControls = new TransferControls(form, "보내는 중", true);
        incomingControls = new TransferControls(form, "받는 중", false);
        section("주변 기기");
        deviceRows = new LinearLayout(this);
        deviceRows.setOrientation(LinearLayout.VERTICAL);
        form.addView(deviceRows);
        shareScreen = button("이 폰 공유 중지", () -> stopService(new Intent(this, RemoteHost.class)));
        styleAction(shareScreen, R.drawable.ic_share_screen);
        shareScreen.setVisibility(View.GONE);
        form.addView(shareScreen);
        hint = text("주변 기기를 검색하고 있습니다…", 14);
        hint.setAccessibilityLiveRegion(View.ACCESSIBILITY_LIVE_REGION_POLITE);
        form.addView(hint);
        form.addView(actionButton("PC 게임", R.drawable.ic_pc_screen, this::chooseGameHost));
        peerSettings = new LinearLayout(this);
        peerSettings.setOrientation(LinearLayout.VERTICAL);
        peerSettings.setImportantForAutofill(View.IMPORTANT_FOR_AUTOFILL_NO_EXCLUDE_DESCENDANTS);
        peerSettings.setPadding(dp(20), dp(12), dp(20), dp(20));
        settingsScreen = page(peerSettings);
        settingsScreen.setVisibility(View.GONE);
        if (Build.VERSION.SDK_INT >= 33) settingsBack = () -> showPeerSettings(false);
        LinearLayout settingsHeader = new LinearLayout(this);
        settingsHeader.setGravity(Gravity.CENTER_VERTICAL);
        settingsHeader.addView(iconButton("뒤로", R.drawable.ic_back, () -> showPeerSettings(false)));
        var settingsTitle = text("설정", 23);
        settingsTitle.setTextColor(0xffa9f1df);
        settingsHeader.addView(settingsTitle);
        peerSettings.addView(settingsHeader);
        section(peerSettings, "내 기기");
        deviceNameInput = edit("이 기기의 이름");
        deviceNameInput.setContentDescription("이 기기의 이름");
        deviceNameInput.setInputType(InputType.TYPE_CLASS_TEXT | InputType.TYPE_TEXT_FLAG_CAP_SENTENCES);
        deviceNameInput.setFilters(new android.text.InputFilter[]{new android.text.InputFilter.LengthFilter(47)});
        deviceNameInput.setText(DeviceService.deviceName(this));
        LinearLayout deviceOptions = new LinearLayout(this);
        addAction(deviceOptions, button("기기 이름 저장", this::renameDevice), R.drawable.ic_pc_screen);
        addAction(deviceOptions, button("이 폰의 접속 키 복사", this::copyOwnKey), R.drawable.ic_trust);
        peerSettings.addView(deviceOptions);
        section(peerSettings, "기기 직접 연결");
        addressInput = edit("PC의 사내망 IPv4 주소");
        addressInput.setInputType(InputType.TYPE_CLASS_TEXT | InputType.TYPE_TEXT_VARIATION_URI);
        hostKeyInput = edit("PC의 원격 접속 키 (64자)");
        hostKeyInput.setInputType(InputType.TYPE_CLASS_TEXT | InputType.TYPE_TEXT_FLAG_NO_SUGGESTIONS);
        addressInput.setText(restorePeer == null && getIntent().getStringExtra("host") != null ?
            getIntent().getStringExtra("host") : preferences.getString("host", ""));
        hostKeyInput.setText(restorePeer == null && getIntent().getStringExtra("hostKey") != null ?
            getIntent().getStringExtra("hostKey") : preferences.getString("hostKey", ""));
        peerSettings.addView(actionButton("기기 직접 등록", R.drawable.ic_pc_screen, this::registerManual));
        peerSettings.addView(actionButton("원격 로그인", R.drawable.ic_pc_screen, this::showRemoteLogin));
        section(peerSettings, "외부망 연결");
        peerSettings.addView(actionButton("중계 서버 설정", R.drawable.ic_connection_settings, this::showRelaySettings));
        peerSettings.addView(actionButton("외부망 기기 등록", R.drawable.ic_pc_screen, () -> registerRelayPeer(null)));
        relayHint = text("", 14);
        relayHint.setVisibility(View.GONE);
        relayHint.setAccessibilityLiveRegion(View.ACCESSIBILITY_LIVE_REGION_POLITE);
        peerSettings.addView(relayHint);
        section(peerSettings, "원격 화면");
        rateInput = new Spinner(this);
        rateInput.setContentDescription("1080p 기준 영상 비트레이트");
        var labels = new ArrayAdapter<String>(this, android.R.layout.simple_spinner_item,
            new String[]{"8 Mbps · 1080p 기준", "12 Mbps · 1080p 기준", "16 Mbps · 1080p 기준",
                         "18 Mbps · 1080p 기준", "20 Mbps · 1080p 기준"});
        labels.setDropDownViewResource(android.R.layout.simple_spinner_dropdown_item);
        rateInput.setAdapter(labels);
        rateInput.setSelection(Math.min(RATES.length - 1, Math.max(0, preferences.getInt("rate", RATES.length - 1))));
        rateInput.setOnItemSelectedListener(new android.widget.AdapterView.OnItemSelectedListener() {
            @Override public void onItemSelected(android.widget.AdapterView<?> parent, View view, int position, long id) {
                preferences.edit().putInt("rate", position).apply();
            }
            @Override public void onNothingSelected(android.widget.AdapterView<?> parent) {}
        });
        peerSettings.addView(rateInput);
        inputOption = actionButton(inputLabel(), R.drawable.ic_remote_touch, this::chooseInputMode);
        peerSettings.addView(inputOption);
        peerSettings.addView(actionButton("원격 터치 설정", R.drawable.ic_remote_touch, () -> startActivity(
            new Intent(android.provider.Settings.ACTION_ACCESSIBILITY_SETTINGS))));
        section(peerSettings, "받은 파일");
        var automaticFiles = new android.widget.Switch(this);
        automaticFiles.setText("승인한 모든 기기의 파일 자동 승인");
        automaticFiles.setChecked(DeviceService.automaticFiles(this));
        automaticFiles.setOnCheckedChangeListener((view, enabled) -> {
            DeviceService.setAutomaticFiles(this, enabled);
            renderDevices(directory());
        });
        peerSettings.addView(automaticFiles, new LinearLayout.LayoutParams(-1, -2));
        folderSummary = text(DownloadFolder.DEFAULT_LABEL, 14);
        peerSettings.addView(folderSummary);
        LinearLayout folders = new LinearLayout(this);
        addAction(folders, button("다운로드 위치 변경", this::chooseDownloadFolder), R.drawable.ic_folder);
        addAction(folders, button("기본 폴더 사용", () -> updateDownloadFolder(null, 0)), R.drawable.ic_receive_file);
        peerSettings.addView(folders);
        settingsHint = text("", 14);
        settingsHint.setAccessibilityLiveRegion(View.ACCESSIBILITY_LIVE_REGION_POLITE);
        peerSettings.addView(settingsHint);
        peerSettings.addView(actionButton("FW3 Transfer 종료", R.drawable.ic_exit, this::exitApp));

        setContentView(root);
        form.setFocusableInTouchMode(true);
        form.requestFocus();
        if (state != null && state.getBoolean("settingsOpen") && restorePeer == null) showPeerSettings(true);
        updateFolderSummary();
    }

    private ScrollView page(LinearLayout content) {
        return page(content, () -> dp(620));
    }

    private ScrollView page(LinearLayout content, IntSupplier widthLimit) {
        ScrollView scroll = new ScrollView(this);
        scroll.addView(content, new FrameLayout.LayoutParams(-1, -2, Gravity.TOP | Gravity.CENTER_HORIZONTAL));
        scroll.addOnLayoutChangeListener((v, l, t, r, b, ol, ot, or, ob) -> {
            int width = Math.min(r - l, widthLimit.getAsInt());
            var layout = content.getLayoutParams();
            if (width > 0 && layout.width != width) {
                layout.width = width;
                content.setLayoutParams(layout);
            }
        });
        root.addView(scroll, new FrameLayout.LayoutParams(-1, -1));
        return scroll;
    }

    private int dp(int value) { return Math.round(value * getResources().getDisplayMetrics().density); }
    private TextView text(String value, int size) {
        TextView view = new TextView(this); view.setText(value); view.setTextSize(size); return view;
    }
    private EditText edit(String label) { return edit(peerSettings, label); }

    private EditText edit(LinearLayout parent, String label) {
        EditText view = new EditText(this);
        view.setSingleLine(true);
        view.setHint(label);
        parent.addView(view, new LinearLayout.LayoutParams(-1, -2));
        return view;
    }
    private void section(String label) { section(form, label); }
    private void section(LinearLayout page, String label) {
        TextView header = text(label, 15);
        header.setAccessibilityHeading(true);
        var layout = new LinearLayout.LayoutParams(-1, -2);
        layout.topMargin = dp(12);
        page.addView(header, layout);
    }
    private void addAction(LinearLayout row, Button action, int icon) {
        styleAction(action, icon);
        row.addView(action, new LinearLayout.LayoutParams(0, -2, 1));
    }
    private void styleAction(Button action, int icon) {
        action.setCompoundDrawablesRelativeWithIntrinsicBounds(icon, 0, 0, 0);
        action.setCompoundDrawablePadding(dp(8));
        action.setGravity(Gravity.START | Gravity.CENTER_VERTICAL);
    }
    private Button actionButton(String label, int icon, Runnable action) {
        Button result = button(label, action);
        styleAction(result, icon);
        return result;
    }
    private Button iconButton(String label, int icon, Runnable action) {
        var result = actionButton("", icon, action);
        result.setContentDescription(label);
        result.setTooltipText(label);
        result.setCompoundDrawablePadding(0);
        result.setPadding(dp(14), 0, dp(14), 0);
        result.setMinWidth(dp(48));
        result.setLayoutParams(new LinearLayout.LayoutParams(dp(48), dp(48)));
        return result;
    }
    private void showPeerSettings(boolean visible) {
        if ((settingsScreen.getVisibility() == View.VISIBLE) == visible) return;
        settingsScreen.setVisibility(visible ? View.VISIBLE : View.GONE);
        homeScreen.setVisibility(visible ? View.GONE : View.VISIBLE);
        if (Build.VERSION.SDK_INT >= 33) {
            if (visible) getOnBackInvokedDispatcher().registerOnBackInvokedCallback(
                android.window.OnBackInvokedDispatcher.PRIORITY_DEFAULT, settingsBack);
            else getOnBackInvokedDispatcher().unregisterOnBackInvokedCallback(settingsBack);
        }
        if (visible) {
            settingsScreen.scrollTo(0, 0);
            updateFolderSummary();
        } else {
            ((android.view.inputmethod.InputMethodManager)getSystemService(INPUT_METHOD_SERVICE))
                .hideSoftInputFromWindow(peerSettings.getWindowToken(), 0);
            form.requestFocus();
        }
    }

    @Override public void onBackPressed() {
        if (request != null) showRemoteMenu();
        else if (mediaSession != null) closeMediaRemote("리모컨 연결을 닫았습니다.");
        else if (settingsScreen.getVisibility() == View.VISIBLE) showPeerSettings(false);
        else super.onBackPressed();
    }
    private boolean checkPeerSettings(String host, String key) {
        if (!host.isEmpty() && key.matches("[0-9a-f]{64}")) return true;
        showPeerSettings(true);
        settingsHint.setText(host.isEmpty() ? "PC의 사내망 IPv4 주소를 입력하세요." : "PC의 원격 접속 키 64자를 입력하세요.");
        return false;
    }
    private Button button(String label, Runnable click) {
        Button result = new Button(this); result.setAllCaps(false); result.setText(label);
        result.setOnClickListener(v -> click.run()); return result;
    }

    private PeerDirectory directory() {
        var devices = DeviceService.current;
        return devices == null ? null : devices.peers;
    }

    private void updateDeviceState() {
        var service = DeviceService.current;
        if (service == null) {
            if (foreground) updateIncomingControls();
            renderDevices(null);
            return;
        }
        identity = service.identity;
        var peers = service.peers;
        if (peers != null && wifiDirectRoute != null) peers.directRoute(wifiDirectRoute);
        if (peers != null && wifiDirect != null) wifiDirect.setNames(peers.wifiDirectNames());
        renderDevices(peers);
        if (peers != null) maybeRequestWifiDirectPermission(peers);
        String notice = service.takeNotice();
        if (notice != null) hint.setText(notice);
        else if (identity != null && hint.getText().toString().equals("주변 기기를 검색하고 있습니다…"))
            hint.setText("");
        if (identity != null && peers != null && restorePeer != null) {
            var peer = peers.device(restorePeer);
            restorePeer = null;
            if (peer != null && peers.paired(peer.key())) startSession(peer);
        }
    }

    private void updateIncomingControls() {
        var service = DeviceService.current;
        incomingControls.update(service == null ? null : service.activeReceive());
    }

    void incomingTransferChanged() { queueTransferUi(INCOMING_TRANSFER); }

    private void queueTransferUi(int directions) {
        if (!foreground || destroying) return;
        if (transferUiUpdates.getAndAccumulate(directions, (pending, changed) -> pending | changed) != 0) return;
        runOnUiThread(this::refreshTransferUi);
    }

    private void refreshTransferUi() {
        int directions = transferUiUpdates.getAndSet(0);
        if (!foreground || destroying) return;
        if ((directions & INCOMING_TRANSFER) != 0) updateIncomingControls();
        if ((directions & OUTGOING_TRANSFER) != 0) outgoingControls.update(fileTransfer);
    }

    private void refreshDevices() {
        var peers = directory();
        if (peers != null) {
            peers.refresh();
            if (wifiDirect != null) wifiDirect.refresh();
            hint.setText("주변 기기를 다시 검색합니다.");
        }
    }

    private final DeviceRows<PeerDirectory.Device, DeviceRow> rows = new DeviceRows<>() {
        String key(PeerDirectory.Device peer) { return peer.key(); }
        DeviceRow create() { return new DeviceRow(); }
        void insert(DeviceRow row, int index) {
            var layout = new LinearLayout.LayoutParams(-1, -2);
            layout.topMargin = dp(6);
            deviceRows.addView(row, index, layout);
        }
        void remove(DeviceRow row) { deviceRows.removeView(row); }
        DeviceRow at(int index) { return (DeviceRow)deviceRows.getChildAt(index); }
        void moveToEnd(DeviceRow row) { deviceRows.bringChildToFront(row); }
    };

    private void renderDevices(PeerDirectory peers) {
        List<PeerDirectory.Device> devices = peers == null ? List.of() : peers.devices();
        if (!devices.isEmpty() && emptyDevices != null && emptyDevices.getParent() != null)
            deviceRows.removeView(emptyDevices);
        boolean autoReceive = !devices.isEmpty() && DeviceService.automaticFiles(this);
        rows.update(devices, (row, peer) -> row.bind(peer, peers, autoReceive));
        if (devices.isEmpty()) {
            if (emptyDevices == null) {
                emptyDevices = text("주변에 연결할 기기가 없습니다.", 14);
                emptyDevices.setPadding(dp(8), dp(10), dp(8), dp(10));
            }
            if (emptyDevices.getParent() == null) deviceRows.addView(emptyDevices);
        }
    }

    private final class DeviceRow extends LinearLayout {
        private final ImageView device, arrow;
        private final FrameLayout icon;
        private ImageView directBadge, gameBadge;
        private final TextView name, description;
        private PeerDirectory.Device peer;
        private String lastState;
        private boolean lastDirect;

        DeviceRow() {
            super(ViewerActivity.this);
            setGravity(Gravity.CENTER_VERTICAL);
            setMinimumHeight(dp(64));
            setPadding(dp(12), dp(8), dp(12), dp(8));
            var surface = new android.graphics.drawable.GradientDrawable();
            surface.setCornerRadius(dp(8));
            surface.setColor(0xff20333b);
            setBackground(new android.graphics.drawable.RippleDrawable(
                android.content.res.ColorStateList.valueOf(0x446bd6c3), surface, null));
            icon = new FrameLayout(getContext());
            addView(icon, new LinearLayout.LayoutParams(dp(28), dp(28)));
            device = new ImageView(getContext());
            icon.addView(device, new FrameLayout.LayoutParams(dp(26), dp(26), Gravity.CENTER));
            var labels = new LinearLayout(getContext());
            labels.setOrientation(LinearLayout.VERTICAL);
            labels.setImportantForAccessibility(IMPORTANT_FOR_ACCESSIBILITY_NO_HIDE_DESCENDANTS);
            var layout = new LinearLayout.LayoutParams(0, -2, 1);
            layout.setMarginStart(dp(12));
            addView(labels, layout);
            name = text("", 17);
            name.setSingleLine(true);
            name.setEllipsize(TextUtils.TruncateAt.END);
            labels.addView(name);
            description = text("", 12);
            labels.addView(description);
            arrow = new ImageView(getContext());
            arrow.setImageResource(R.drawable.ic_more);
            addView(arrow, new LinearLayout.LayoutParams(dp(20), dp(20)));
            setFocusable(true);
            setOnClickListener(anchor -> {
                if (!peer.linuxLogin()) showDeviceMenu(anchor, peer);
                else if (peer.online()) showRemoteLogin(peer, false);
            });
            setOnLongClickListener(anchor -> {
                var target = peer;
                if (!target.linuxLogin() || !target.online()) return false;
                var menu = new PopupMenu(getContext(), anchor);
                menu.getMenu().add("SSH로 다시 인증…");
                menu.setOnMenuItemClickListener(item -> { showRemoteLogin(target, true); return true; });
                menu.show();
                return true;
            });
        }

        private ImageView badge(ImageView view, boolean visible, int resource, int side) {
            if (visible && view == null) {
                view = new ImageView(getContext());
                view.setImageResource(resource);
                icon.addView(view, new FrameLayout.LayoutParams(dp(16), dp(16), Gravity.BOTTOM | side));
            }
            if (view != null) view.setVisibility(visible ? VISIBLE : GONE);
            return view;
        }

        @Override public CharSequence getAccessibilityClassName() { return Button.class.getName(); }

        void bind(PeerDirectory.Device next, PeerDirectory peers, boolean autoReceive) {
            Boolean external = peers.relayOnline(next.key());
            boolean paired = peers.paired(next.key());
            boolean direct = paired && wifiDirectAvailable.contains(next.key());
            String presence = next.online() ? "온라인" : !peers.relayPeer(next.key()) ? "오프라인" :
                external == null ? "외부망" : external ? "외부망 온라인" : "외부망 오프라인";
            String approval = next.linuxLogin() ? (linuxLoginTrusted(next.key()) ? " · 인증됨" : " · 인증 안됨") :
                !paired ? " · 승인 전" : autoReceive || peers.automatic(next.key()) ? " · 자동 수신" : " · 승인됨";
            String state = presence + approval + (next.appVersion().isEmpty() ? "" : " · v" + next.appVersion());
            var previous = peer;
            peer = next;
            if (previous != null && previous.sameMetadata(next) && previous.online() == next.online() &&
                state.equals(lastState) && direct == lastDirect) return;
            lastState = state;
            lastDirect = direct;
            boolean online = next.online() || Boolean.TRUE.equals(external);
            boolean games = next.online() && next.hasApps();
            boolean available = !next.linuxLogin() || next.online();
            device.setImageResource(next.android() ? R.drawable.ic_device_android :
                next.linuxDevice() ? R.drawable.ic_device_linux : R.drawable.ic_device_windows);
            device.setAlpha(online ? 1f : .50f);
            directBadge = badge(directBadge, direct, R.drawable.ic_wifi_direct, Gravity.LEFT);
            gameBadge = badge(gameBadge, games, R.drawable.ic_registered_games, Gravity.RIGHT);
            if (!TextUtils.equals(name.getText(), next.name())) name.setText(next.name());
            description.setText(next.linuxLogin() ? state + " · 원격 로그인" :
                direct ? state + " · Wi-Fi Direct" : state);
            description.setTextColor(online ? 0xffa9f1df : 0xffb3c3c8);
            setContentDescription(next.name() + ", " + (next.android() ? "Android" :
                next.linuxDevice() ? "Linux" : "Windows") + (next.linuxLogin() ? ", 원격 로그인" : ", 기기 메뉴"));
            setStateDescription(state + (direct ? ", Wi-Fi Direct 연결 가능" : "") +
                (games ? ", 등록된 게임 있음" : ""));
            setEnabled(available);
            setClickable(available);
            setLongClickable(next.linuxLogin() && next.online());
            arrow.setVisibility(available ? VISIBLE : INVISIBLE);
        }
    }

    private void showDeviceMenu(View anchor, PeerDirectory.Device peer) {
        var peers = directory();
        if (peers == null) return;
        boolean approved = peers.paired(peer.key());
        var menu = new PopupMenu(this, anchor, Gravity.END);
        menu.setForceShowIcon(true);
        menu.getMenu().add(0, 1, 0, "화면 보기").setIcon(R.drawable.ic_pc_screen).setEnabled(approved);
        if (!peer.android()) menu.getMenu().add(0, 10, 1, "화면 보기 · 폰에 맞춤…")
            .setIcon(R.drawable.ic_pc_screen).setEnabled(approved);
        if (!peer.android()) menu.getMenu().add(0, 7, 1, "PC 리모컨 · 멀티미디어")
            .setIcon(R.drawable.ic_media_play_pause).setEnabled(approved && peer.online());
        if (!peer.android() && peer.online() && peer.hasApps())
            menu.getMenu().add(0, 11, 1, "게임 실행").setIcon(R.drawable.ic_registered_games).setEnabled(approved);
        menu.getMenu().add(0, 2, 1, "파일 보내기").setIcon(R.drawable.ic_send_file).setEnabled(approved);
        menu.getMenu().add(0, 8, 2, "폴더 보내기").setIcon(R.drawable.ic_folder).setEnabled(approved);
        menu.getMenu().add(0, 3, 2, "이 폰 화면 공유").setIcon(R.drawable.ic_share_screen).setEnabled(approved);
        if (PeerDirectory.keyValid(peer.key())) {
            menu.getMenu().add(0, 9, 5, peers.relayPeer(peer.key()) ? "외부망 기기 편집" : "외부망 기기로 등록")
                .setIcon(R.drawable.ic_trust);
        }
        if (approved) {
            boolean allAutomatic = DeviceService.automaticFiles(this);
            menu.getMenu().add(0, 4, 3, "이 기기에서 자동 수신").setIcon(R.drawable.ic_receive_file)
                .setCheckable(true).setChecked(allAutomatic || peers.automatic(peer.key())).setEnabled(!allAutomatic);
            menu.getMenu().add(0, 5, 4, "기기 승인 해제").setIcon(R.drawable.ic_trust);
        } else {
            menu.getMenu().add(0, 6, 3, "기기 승인").setIcon(R.drawable.ic_trust);
        }
        menu.setOnMenuItemClickListener(command -> {
            switch (command.getItemId()) {
                case 1: startSession(peer); break;
                case 11: openPeerAppCatalog(peer); break;
                case 10: chooseMobileDisplay(peer); break;
                case 2: pickFiles(peer, false); break;
                case 8: pickFiles(peer, true); break;
                case 9: registerRelayPeer(peer); break;
                case 3: askToShareScreen(peer); break;
                case 4:
                    boolean enabled = !peers.automatic(peer.key());
                    peers.automatic(peer.key(), enabled);
                    hint.setText(peer.name() + (enabled ? "에서 보낸 파일을 자동으로 받습니다." : "에서 보낸 파일을 받기 전에 확인합니다."));
                    break;
                case 5:
                    peers.forget(peer.key());
                    if (foreground) resumeWifiDirect();
                    if (peer.key().equals(shareKey) && RemoteHost.running)
                        stopService(new Intent(this, RemoteHost.class));
                    break;
                case 6: confirmPeer(peers, peer); break;
                case 7: startMediaRemote(peer); break;
                default: return false;
            }
            return true;
        });
        menu.show();
    }

    private boolean enrollingLinux;

    private boolean linuxLoginTrusted(String key) {
        return PeerDirectory.keyValid(key) && getPreferences(MODE_PRIVATE).getBoolean("linuxEnrolled." + key, false);
    }

    private void showRemoteLogin() {
        showPeerSettings(false);
        refreshDevices();
        hint.setText("주변 기기에서 연결할 Linux 서버를 선택하세요.");
    }

    private void connectLinuxLogin(PeerDirectory.Device peer) {
        var endpoint = InetAddresses.parseNumericAddress(peer.address());
        getPreferences(MODE_PRIVATE).edit().remove("resumeSession").apply();
        resumable = false;
        retries = 0;
        retryAfter = 0;
        showSession(new Request(endpoint, REMOTE_LOGIN_PORT, peer.key(), RATES[rateInput.getSelectedItemPosition()],
            null, 0, false, false, null, false, null, null), "원격 로그인 화면에 연결하고 있습니다…");
    }

    private void showRemoteLogin(PeerDirectory.Device peer, boolean reenroll) {
        if (enrollingLinux || !PeerDirectory.keyValid(peer.key())) return;
        if (!reenroll && linuxLoginTrusted(peer.key())) { connectLinuxLogin(peer); return; }
        var service = DeviceService.current;
        if (service == null || !PeerDirectory.keyValid(service.fingerprint)) {
            hint.setText("이 기기의 FW3 키를 준비한 뒤 다시 시도하세요.");
            return;
        }
        String viewerKey = service.fingerprint;
        var fields = new LinearLayout(this);
        fields.setOrientation(LinearLayout.VERTICAL);
        fields.setPadding(dp(24), dp(8), dp(24), dp(8));
        var account = new EditText(this);
        account.setSingleLine(true);
        account.setHint("SSH 계정 이름");
        account.setInputType(InputType.TYPE_CLASS_TEXT | InputType.TYPE_TEXT_FLAG_NO_SUGGESTIONS);
        fields.addView(account);
        var password = new EditText(this);
        password.setSingleLine(true);
        password.setHint("SSH 비밀번호");
        password.setInputType(InputType.TYPE_CLASS_TEXT | InputType.TYPE_TEXT_VARIATION_PASSWORD);
        password.setSaveEnabled(false);
        password.setImportantForAutofill(View.IMPORTANT_FOR_AUTOFILL_NO);
        password.setImeOptions(android.view.inputmethod.EditorInfo.IME_FLAG_NO_PERSONALIZED_LEARNING);
        fields.addView(password);
        var dialog = new AlertDialog.Builder(this).setTitle(peer.name() + " · 최초 등록").setView(fields)
            .setPositiveButton("SSH 인증", null).setNegativeButton("닫기", null).create();
        dialog.getWindow().addFlags(WindowManager.LayoutParams.FLAG_SECURE);
        dialog.setOnShowListener(ignored -> dialog.getButton(AlertDialog.BUTTON_POSITIVE).setOnClickListener(button -> {
            String name = account.getText().toString().trim();
            if (!name.matches("[A-Za-z0-9_.-]{1,64}")) { account.setError("SSH 계정 이름을 확인하세요."); return; }
            if (password.length() == 0) { password.setError("SSH 비밀번호를 입력하세요."); return; }
            var utf8 = java.nio.charset.StandardCharsets.UTF_8.encode(java.nio.CharBuffer.wrap(password.getText()));
            byte[] secret = new byte[utf8.remaining()];
            utf8.get(secret);
            if (utf8.hasArray()) java.util.Arrays.fill(utf8.array(), (byte)0);
            password.getText().clear();
            dialog.dismiss();
            enrollingLinux = true;
            hint.setText("SSH로 Linux의 호스트 키를 확인하고 있습니다…");
            new Thread(() -> {
                try {
                    var known = new java.io.File(getFilesDir(), "linux-ssh-known-hosts");
                    String key = LinuxSsh.enroll(known, peer.address(), name, secret,
                        viewerKey, peer.key(), this::confirmLinuxSshHost);
                    if (!peer.key().equals(key)) throw new java.io.IOException("SSH에서 받은 키와 기기 광고의 키가 다릅니다. 기기를 새로 고침하세요.");
                    runOnUiThread(() -> {
                        enrollingLinux = false;
                        if (destroying) return;
                        getPreferences(MODE_PRIVATE).edit().putBoolean("linuxEnrolled." + key, true).apply();
                        updateDeviceState();
                        if (foreground && request == null) connectLinuxLogin(peer);
                    });
                } catch (Exception error) {
                    runOnUiThread(() -> {
                        enrollingLinux = false;
                        if (!destroying) hint.setText("SSH 등록 실패 · " + error.getMessage());
                    });
                } finally { java.util.Arrays.fill(secret, (byte)0); }
            }, "FW3 Linux SSH registration").start();
        }));
        dialog.show();
    }

    private boolean confirmLinuxSshHost(String fingerprint) {
        var approval = new java.util.concurrent.CompletableFuture<Boolean>();
        runOnUiThread(() -> {
            if (!foreground || destroying || approval.isDone()) { approval.complete(false); return; }
            new AlertDialog.Builder(this).setTitle("SSH 서버 확인")
                .setMessage("Linux 콘솔 또는 관리자가 알려 준 SSH 지문과 비교하세요.\n\n" + fingerprint)
                .setPositiveButton("지문 일치", (dialog, which) -> approval.complete(true))
                .setNegativeButton("취소", (dialog, which) -> approval.complete(false))
                .setOnCancelListener(dialog -> approval.complete(false)).show();
        });
        try { return approval.get(90, TimeUnit.SECONDS); }
        catch (Exception error) { approval.complete(false); return false; }
    }
    private String wifiDirectPermission() {
        return Build.VERSION.SDK_INT >= 33 ? android.Manifest.permission.NEARBY_WIFI_DEVICES :
            android.Manifest.permission.ACCESS_FINE_LOCATION;
    }

    private void maybeRequestWifiDirectPermission(PeerDirectory peers) {
        if (!foreground || askingNotificationPermission || !getPackageManager().hasSystemFeature("android.hardware.wifi.direct"))
            return;
        var preferences = getPreferences(MODE_PRIVATE);
        if (preferences.getBoolean(WIFI_DIRECT_PERMISSION_ASKED, false) ||
            checkSelfPermission(wifiDirectPermission()) == android.content.pm.PackageManager.PERMISSION_GRANTED) return;
        if (peers.devices().stream().noneMatch(peer -> !peer.android() && peers.paired(peer.key()))) return;
        preferences.edit().putBoolean(WIFI_DIRECT_PERMISSION_ASKED, true).apply();
        requestPermissions(new String[]{wifiDirectPermission()}, WIFI_DIRECT_PERMISSION);
    }

    private void resumeWifiDirect() {
        if (checkSelfPermission(wifiDirectPermission()) != android.content.pm.PackageManager.PERMISSION_GRANTED) return;
        if (wifiDirect == null) {
            wifiDirect = new WifiDirectLink(this,
                route -> {
                    wifiDirectRoute = route;
                    wifiDirectKey = route == null ? "" : route.key();
                    var current = directory();
                    if (current != null) current.directRoute(route);
                    if (!destroying && request != null && request.direct() != null && !request.direct().equals(route))
                        handleDirectLoss(request, resumable);
                }, available -> {
                    if (wifiDirectAvailable.equals(available)) return;
                    wifiDirectAvailable = available;
                    renderDevices(directory());
                }, message -> hint.setText(message));
        }
        var peers = directory();
        if (peers != null) wifiDirect.setNames(peers.wifiDirectNames());
        wifiDirect.resume();
    }

    private void preferWifiDirect(PeerDirectory.Device peer, java.util.function.Consumer<WifiDirectLink.Route> action) {
        if (preparingDirect) return;
        if (wifiDirect == null || !wifiDirect.available(peer.key()) ||
            (wifiDirectRoute != null && !wifiDirectRoute.key().equals(peer.key()) &&
                (fileTransfer != null || request != null || mediaSession != null || RemoteHost.running))) {
            action.accept(null);
            return;
        }
        preparingDirect = true;
        hint.setText(peer.name() + "에 Wi-Fi Direct로 연결하는 중…");
        wifiDirect.connect(peer.key(), route -> {
            preparingDirect = false;
            var peers = directory();
            if (!destroying && !isFinishing() && peers != null && peers.paired(peer.key())) action.accept(route);
        });
    }

    private PeerDirectory.Device lanPeer(PeerDirectory.Device peer) {
        var peers = directory();
        var lan = peers == null ? null : peers.lanDevice(peer.key());
        return lan == null ? peer : lan;
    }

    private void closeWifiDirect() {
        if (wifiDirect == null) return;
        wifiDirect.close();
        var peers = directory();
        if (peers != null) peers.directRoute(null);
        wifiDirect = null;
        preparingDirect = false;
        wifiDirectKey = "";
        wifiDirectRoute = null;
    }

    private void confirmPeer(PeerDirectory peers, PeerDirectory.Device peer) {
        new AlertDialog.Builder(this).setTitle(peer.name() + " 승인")
            .setMessage("상대 기기의 ‘내 원격 접속 키’와 일치하는지 확인하세요.\n\n" + peer.key())
            .setPositiveButton("키가 일치합니다", (dialog, action) -> rememberPeer(peers, peer))
            .setNegativeButton("취소", null).show();
    }

    private void registerManual() {
        var peers = directory();
        if (peers == null) return;
        String host = addressInput.getText().toString().trim();
        String key = hostKeyInput.getText().toString().replaceAll("\\s+", "").toLowerCase(Locale.ROOT);
        if (!checkPeerSettings(host, key)) return;
        var existing = peers.device(key);
        rememberPeer(peers, new PeerDirectory.Device(key, existing == null ? "등록한 PC" : existing.name(),
            host, 0, existing != null && existing.android()));
    }

    private void rememberPeer(PeerDirectory peers, PeerDirectory.Device peer) {
        try {
            peers.remember(peer);
            sendAnnouncementSilently(peer.address());
            message(peer.name() + "을(를) 승인했습니다.");
        } catch (Exception problem) { error("기기 승인", problem); }
    }

    private void announceTo(InetAddress pc) throws Exception {
        var peers = directory();
        if (peers != null) peers.announce(pc);
    }

    private void sendAnnouncementSilently(String host) {
        new Thread(() -> {
            try { announceTo(Transport.lanAddress(host)); }
            catch (Exception ignored) {}
        }, "FW3 announce").start();
    }

    private void copyOwnKey() {
        var service = DeviceService.current;
        if (service == null || service.fingerprint == null) return;
        ((ClipboardManager)getSystemService(CLIPBOARD_SERVICE)).setPrimaryClip(
            ClipData.newPlainText("FW3 기기 키", service.fingerprint));
        message("이 폰의 접속 키를 복사했습니다.");
    }

    private void renameDevice() {
        try {
            DeviceService.rename(this, deviceNameInput.getText().toString());
            deviceNameInput.setText(DeviceService.deviceName(this));
            message("기기 이름을 저장했습니다.");
        } catch (IllegalArgumentException failure) { message(failure.getMessage()); }
    }

    private void chooseDownloadFolder() {
        var picker = new Intent(Intent.ACTION_OPEN_DOCUMENT_TREE)
            .addFlags(Intent.FLAG_GRANT_READ_URI_PERMISSION | Intent.FLAG_GRANT_WRITE_URI_PERMISSION |
                      Intent.FLAG_GRANT_PERSISTABLE_URI_PERMISSION | Intent.FLAG_GRANT_PREFIX_URI_PERMISSION);
        Uri current = DownloadFolder.get(this);
        if (current != null) picker.putExtra(DocumentsContract.EXTRA_INITIAL_URI, current);
        startActivityForResult(picker, PICK_FOLDER);
    }

    private void updateFolderSummary() {
        Uri folder = DownloadFolder.get(this);
        if (folder == null) {
            folderSummary.setText("저장 위치 · " + DownloadFolder.DEFAULT_LABEL);
            return;
        }
        new Thread(() -> {
            String name = DownloadFolder.label(this, folder);
            runOnUiThread(() -> {
                if (!destroying && folder.equals(DownloadFolder.get(this)))
                    folderSummary.setText("저장 위치 · " + name);
            });
        }, "FW3 download location").start();
    }

    private void storeDownloadFolder(Intent result) {
        Uri uri = result.getData();
        if (uri != null) updateDownloadFolder(uri, result.getFlags());
    }

    private void updateDownloadFolder(Uri uri, int flags) {
        DownloadFolder.configureAsync(this, uri, flags, failure -> runOnUiThread(() -> {
            if (destroying || isFinishing()) return;
            if (failure == null) updateFolderSummary();
            else error("다운로드 위치", failure);
        }));
    }

    private void exitApp() {
        stopService(new Intent(this, RemoteHost.class));
        stopService(new Intent(this, DeviceService.class));
        finishAndRemoveTask();
    }

    private RelayRoute savedRelay(PeerDirectory.Device peer) {
        var service = DeviceService.current;
        return service != null && service.relayContact(peer.key()) ? service.relayRoute() : null;
    }

    private InetAddress transferAddress(PeerDirectory.Device peer, RelayRoute route) throws Exception {
        if (route != null && !peer.online()) return null;
        if ("relay".equals(peer.address())) throw new java.io.IOException("설정에서 중계 서버를 등록하세요.");
        return Transport.lanAddress(peer.address());
    }

    private void pickFiles(PeerDirectory.Device peer, boolean folder) {
        if (fileTransfer != null || identity == null) {
            hint.setText("파일 전송이 끝난 뒤 다시 시도하세요.");
            return;
        }
        pendingFileKey = peer.key();
        openFilePicker(folder);
    }

    private void openFilePicker(boolean folder) {
        if (folder) {
            startActivityForResult(new Intent(Intent.ACTION_OPEN_DOCUMENT_TREE)
                .addFlags(Intent.FLAG_GRANT_READ_URI_PERMISSION), PICK_SEND_FOLDER);
            return;
        }
        Intent picker = new Intent(Intent.ACTION_OPEN_DOCUMENT);
        picker.addCategory(Intent.CATEGORY_OPENABLE);
        picker.putExtra(Intent.EXTRA_ALLOW_MULTIPLE, true);
        picker.setType("*/*");
        startActivityForResult(picker, PICK_FILE);
    }

    @Override protected void onActivityResult(int requestCode, int resultCode, Intent data) {
        super.onActivityResult(requestCode, resultCode, data);
        if (requestCode == OPEN_DEVICE_FILE || requestCode == SAVE_DEVICE_FILE || requestCode == OPEN_RELAY_FILE) {
            if (resultCode == RESULT_OK && data != null && data.getData() != null)
                handleSettingsFile(requestCode, data.getData());
            return;
        }
        if (requestCode == PICK_FILE || requestCode == PICK_SEND_FOLDER) {
            var peers = directory();
            var peer = peers == null ? null : peers.device(pendingFileKey);
            pendingFileKey = null;
            if (resultCode != RESULT_OK || data == null || peer == null) return;
            if (requestCode == PICK_SEND_FOLDER) {
                Uri source = data.getData();
                if (source == null) return;
                preferWifiDirect(peer, direct -> {
                    try { startFileJob(peer, direct).startFolder(source); }
                    catch (Exception problem) { error("폴더 전송", problem); }
                });
                return;
            }
            var files = new ArrayList<Uri>();
            var items = data.getClipData();
            if (items != null) {
                for (int index = 0; index < items.getItemCount(); index++) {
                    Uri file = items.getItemAt(index).getUri();
                    if (file != null) files.add(file);
                }
            } else if (data.getData() != null) files.add(data.getData());
            if (!files.isEmpty()) sendFiles(peer, files);
        }
        if (requestCode == PICK_FOLDER && resultCode == RESULT_OK && data != null) storeDownloadFolder(data);
        if (requestCode == SHARE_SCREEN) {
            RelayRoute route = shareRoute;
            shareRoute = null;
            if (resultCode != RESULT_OK || data == null) return;
            if (shareHost == null && route == null) {
                message("중계 연결 정보를 다시 입력하고 화면 공유를 시작하세요.");
                return;
            }
            var metrics = getWindowManager().getMaximumWindowMetrics().getBounds();
            try {
                var service = new Intent(this, RemoteHost.class)
                    .putExtra("result", resultCode).putExtra("projection", data)
                    .putExtra("host", shareHost).putExtra("key", shareKey)
                    .putExtra("width", metrics.width()).putExtra("height", metrics.height())
                    .putExtra("density", getResources().getDisplayMetrics().densityDpi);
                byte[] relayKey = route == null ? null : route.keyBytes();
                try {
                    if (route != null) service.putExtra("relayHost", route.host())
                        .putExtra("relayPort", route.port()).putExtra("relayKey", relayKey);
                    startForegroundService(service);
                } finally {
                    if (relayKey != null) java.util.Arrays.fill(relayKey, (byte) 0);
                }
                hint.setText("화면 공유 대기 중 · PC에서 이 폰의 원격 화면을 여세요.");
                if (shareHost != null) sendAnnouncementSilently(shareHost);
            } catch (Exception problem) { error("폰 화면 공유", problem); }
        }
    }

    private void askToShareScreen(PeerDirectory.Device peer) {
        if (RemoteHost.running) {
            hint.setText("현재 화면 공유를 중지한 뒤 다른 기기에 연결하세요.");
            return;
        }
        preferWifiDirect(peer, direct -> {
            try {
                RelayRoute route = savedRelay(peer);
                var address = fallbackAddress(peer, route, direct);
                if (address == null && route == null && direct != null) address = direct.address();
                requestScreenShare(address == null ? null : address.getHostAddress(), peer.key(), route);
            } catch (Exception problem) { error("폰 화면 공유", problem); }
        });
    }

    private void requestScreenShare(String host, String key, RelayRoute route) {
        if (!RemoteInput.isConnected()) {
            new AlertDialog.Builder(this).setTitle("PC에서 폰 제어")
                .setMessage("PC의 마우스와 키보드를 사용하려면 접근성 설정에서 FW3 Transfer 원격 입력을 켜세요.")
                .setPositiveButton("접근성 설정", (dialog, which) ->
                    startActivity(new Intent(android.provider.Settings.ACTION_ACCESSIBILITY_SETTINGS)))
                .setNeutralButton("화면만 공유", (dialog, which) -> startScreenProjection(host, key, route))
                .setNegativeButton("취소", null).show();
            return;
        }
        startScreenProjection(host, key, route);
    }

    private void startScreenProjection(String host, String key, RelayRoute route) {
        shareHost = host;
        shareKey = key;
        shareRoute = route;
        var projection = getSystemService(MediaProjectionManager.class);
        var permission = Build.VERSION.SDK_INT >= 34 ?
            projection.createScreenCaptureIntent(MediaProjectionConfig.createConfigForDefaultDisplay()) :
            projection.createScreenCaptureIntent();
        startActivityForResult(permission, SHARE_SCREEN);
    }

    private void updateShareButton() {
        shareScreen.setVisibility(RemoteHost.running ? View.VISIBLE : View.GONE);
    }

    private void sendFiles(PeerDirectory.Device peer, List<Uri> files) {
        preferWifiDirect(peer, direct -> {
            try { startFileJob(peer, direct).start(files); }
            catch (Exception problem) { error("파일 전송", problem); }
        });
    }

    private FileTransfer startFileJob(PeerDirectory.Device peer, WifiDirectLink.Route direct) throws Exception {
        if (identity == null || fileTransfer != null) throw new java.io.IOException("다른 전송을 먼저 마치세요.");
        RelayRoute route = savedRelay(peer);
        InetAddress address = fallbackAddress(peer, route, direct);
        fileTransfer = new FileTransfer(getApplicationContext(), identity, address, peer.key(),
            message -> runOnUiThread(() -> { if (!destroying) hint.setText(message); }),
            message -> runOnUiThread(() -> {
                fileTransfer = null;
                if (!destroying) {
                    queueTransferUi(OUTGOING_TRANSFER);
                    hint.setText(message);
                }
            }), route, direct);
        fileTransfer.observeTransfer(() -> queueTransferUi(OUTGOING_TRANSFER));
        outgoingControls.update(fileTransfer);
        homeScreen.scrollTo(0, 0);
        hint.setText(peer.name() + "에 보낼 파일을 준비하고 있습니다…");
        return fileTransfer;
    }

    private InetAddress fallbackAddress(PeerDirectory.Device peer, RelayRoute relay, WifiDirectLink.Route direct) throws Exception {
        try { return transferAddress(lanPeer(peer), relay); }
        catch (Exception failure) {
            if (direct == null) throw failure;
            return null;
        }
    }

    private final class TransferControls {
        private final LinearLayout panel;
        private final Button pause, resume, stop;
        private final TextView heading, name, amount, speed;
        private final String title;
        private int percent = -1;
        private final boolean outgoing;
        private FileTransfer job;
        private final Runnable expireRate = this::updateSpeed;

        TransferControls(LinearLayout form, String title, boolean outgoing) {
            this.outgoing = outgoing;
            panel = new LinearLayout(ViewerActivity.this);
            panel.setOrientation(LinearLayout.VERTICAL);
            this.title = title;
            heading = text(title, 14);
            heading.setAccessibilityHeading(true);
            heading.setAccessibilityLiveRegion(View.ACCESSIBILITY_LIVE_REGION_POLITE);
            panel.addView(heading);
            name = text("", 14);
            name.setSingleLine();
            name.setEllipsize(TextUtils.TruncateAt.MIDDLE);
            amount = text("", 13);
            amount.setAccessibilityDelegate(new View.AccessibilityDelegate() {
                @Override public void onInitializeAccessibilityNodeInfo(View host,
                        android.view.accessibility.AccessibilityNodeInfo info) {
                    super.onInitializeAccessibilityNodeInfo(host, info);
                    if (percent >= 0) info.setStateDescription(percent + "%");
                }
            });
            speed = text("", 13);
            for (var line : List.of(name, amount, speed)) {
                line.setVisibility(View.GONE);
                panel.addView(line);
            }
            var buttons = new LinearLayout(ViewerActivity.this);
            pause = button("일시 정지", () -> request('P'));
            resume = button("재개", () -> request('R'));
            stop = button("정지", () -> request('S'));
            for (var action : List.of(pause, resume, stop)) {
                action.setContentDescription((outgoing ? "파일 보내기 " : "파일 받기 ") + action.getText());
                buttons.addView(action, new LinearLayout.LayoutParams(0, -2, 1));
            }
            panel.addView(buttons);
            panel.setVisibility(View.GONE);
            form.addView(panel);
        }

        void update(FileTransfer transfer) {
            job = transfer;
            var state = job == null ? FileTransfer.ControlState.unavailable : job.controlState();
            panel.setVisibility(job != null && (outgoing || state != FileTransfer.ControlState.unavailable) ?
                View.VISIBLE : View.GONE);
            String label = switch (state) {
                case paused -> outgoing ? "보내기 일시 정지" : "받기 일시 정지";
                case pending -> outgoing ? "보내기 요청 처리 중" : "받기 요청 처리 중";
                default -> title;
            };
            if (!TextUtils.equals(heading.getText(), label)) heading.setText(label);
            pause.setEnabled(state == FileTransfer.ControlState.running);
            resume.setEnabled(state == FileTransfer.ControlState.paused);
            stop.setEnabled(state != FileTransfer.ControlState.pending);
            var progress = job == null ? null : job.progress();
            int visibility = progress == null ? View.GONE : View.VISIBLE;
            name.setVisibility(visibility);
            amount.setVisibility(visibility);
            speed.setVisibility(visibility);
            if (progress != null) {
                if (!TextUtils.equals(name.getText(), progress.file())) name.setText(progress.file());
                String value = progress.route() + " · " + formatBytes(progress.done()) + " / " +
                    formatBytes(progress.total());
                percent = progress.total() <= 0 ? -1 : progress.done() >= progress.total() ? 100 :
                    Math.min(99, (int)(100.0 * progress.done() / progress.total()));
                if (!TextUtils.equals(amount.getText(), value)) amount.setText(value);
            }
            updateSpeed();
        }

        private String formatBytes(long bytes) {
            return Formatter.formatShortFileSize(ViewerActivity.this, bytes);
        }

        private void updateSpeed() {
            stopRateTimer();
            if (!foreground) return;
            var progress = job == null ? null : job.progress();
            if (progress == null) return;
            long remaining = 1_000 - (SystemClock.elapsedRealtime() - progress.updatedAt());
            long current = remaining > 0 && !job.isPaused() ? progress.currentRate() : 0;
            speed.setText("현재 " + formatBytes(current) + "/s · 평균 " + formatBytes(progress.averageRate()) + "/s");
            if (current > 0) panel.postDelayed(expireRate, remaining);
        }

        void stopRateTimer() { panel.removeCallbacks(expireRate); }

        private void request(char command) {
            if (job != null && !job.requestControl(command) && command == 'S' && outgoing &&
                    job.controlState() == FileTransfer.ControlState.unavailable) job.cancel();
            update(job);
        }
    }

    private LinearLayout dialogFields() {
        var fields = new LinearLayout(this);
        fields.setOrientation(LinearLayout.VERTICAL);
        int space = dp(24);
        fields.setPadding(space, dp(12), space, 0);
        return fields;
    }

    private boolean savingRelay;

    private record DeviceFile(String name, String key, boolean android) {}
    private record RelayFile(String host, String port, String relayKey, DeviceFile server) {}

    private void settingsFilePicker(int request) {
        var intent = new Intent(request == SAVE_DEVICE_FILE ? Intent.ACTION_CREATE_DOCUMENT : Intent.ACTION_OPEN_DOCUMENT)
            .addCategory(Intent.CATEGORY_OPENABLE).setType(request == SAVE_DEVICE_FILE ? "application/octet-stream" : "*/*");
        intent.putExtra(DocumentsContract.EXTRA_INITIAL_URI,
            DocumentsContract.buildDocumentUri("com.android.externalstorage.documents", "primary:Download"));
        if (request == SAVE_DEVICE_FILE) intent.putExtra(Intent.EXTRA_TITLE, "FW3-device.fw3device");
        startActivityForResult(intent, request);
    }

    private void handleSettingsFile(int request, Uri uri) {
        var service = DeviceService.current;
        if (service == null || service.fingerprint == null) {
            relayFeedback("기기가 시작되면 파일을 다시 여세요.");
            return;
        }
        final String own = service.fingerprint;
        final String name = DeviceService.deviceName(this);
        new Thread(() -> {
            try {
                if (request == SAVE_DEVICE_FILE) {
                    try (var stream = getContentResolver().openOutputStream(uri, "wt")) {
                        if (stream == null) throw new java.io.IOException("기기 파일을 열 수 없습니다.");
                        stream.write(("FW3-DEVICE/1\nandroid\n" + own + "\n" + name)
                            .getBytes(java.nio.charset.StandardCharsets.UTF_8));
                    }
                    runOnUiThread(() -> relayFeedback("내 기기 파일을 저장했습니다."));
                    return;
                }
                var bytes = new byte[1025];
                int used = 0;
                try (var stream = getContentResolver().openInputStream(uri)) {
                    if (stream == null) throw new java.io.IOException("설정 파일을 열 수 없습니다.");
                    while (used < bytes.length) {
                        int count = stream.read(bytes, used, bytes.length - used);
                        if (count <= 0) break;
                        used += count;
                    }
                }
                if (used >= bytes.length) throw new java.io.IOException("설정 파일이 너무 큽니다.");
                String[] fields = java.nio.charset.StandardCharsets.UTF_8.newDecoder()
                    .decode(java.nio.ByteBuffer.wrap(bytes, 0, used)).toString().split("\r?\n");
                if (request == OPEN_DEVICE_FILE && fields.length == 4 && fields[0].equals("FW3-DEVICE/1") &&
                    (fields[1].equals("windows") || fields[1].equals("android")) && PeerDirectory.keyValid(fields[2])) {
                    var card = new DeviceFile(fields[3], fields[2], fields[1].equals("android"));
                    runOnUiThread(() -> registerRelayPeer(null, card));
                    return;
                }
                if (request == OPEN_RELAY_FILE && fields.length == 7 && fields[0].equals("FW3-RELAY/1") &&
                    fields[1].equals(own) && PeerDirectory.keyValid(fields[5]) && !fields[5].equals(own)) {
                    RelayRoute.parse(fields[2], Integer.parseInt(fields[3]), fields[4]);
                    var setup = new RelayFile(fields[2], fields[3], fields[4], new DeviceFile(fields[6], fields[5], false));
                    runOnUiThread(() -> showRelaySettings(setup));
                    return;
                }
                throw new java.io.IOException("이 기기용 FW3 설정 파일을 선택하세요.");
            } catch (Exception problem) {
                runOnUiThread(() -> relayFeedback("FW3 설정 파일을 읽거나 저장할 수 없습니다."));
            }
        }, "FW3 settings file").start();
    }

    private void showRelaySettings() { showRelaySettings(null); }

    private void showRelaySettings(RelayFile setup) {
        if (savingRelay) return;
        var fields = dialogFields();
        var server = edit(fields, "중계 서버 주소");
        server.setInputType(InputType.TYPE_CLASS_TEXT | InputType.TYPE_TEXT_VARIATION_URI);
        var preferences = getPreferences(MODE_PRIVATE);
        String savedHost = RelayPreferences.host(this);
        int savedPort = RelayPreferences.port(this);
        server.setText(savedHost.isEmpty() ? preferences.getString("relayHost", "") : savedHost);
        var port = edit(fields, "중계 서버 포트");
        port.setInputType(InputType.TYPE_CLASS_NUMBER);
        port.setText(Integer.toString(savedHost.isEmpty() ? preferences.getInt("relayPort", 47641) : savedPort));
        boolean stored = RelayPreferences.stored(this);
        var relayKey = edit(fields, stored ? "중계 키 · 비워두면 저장된 키 사용" : "이 기기의 중계 키 (64자)");
        relayKey.setInputType(InputType.TYPE_CLASS_TEXT | InputType.TYPE_TEXT_VARIATION_PASSWORD);
        var receive = new android.widget.Switch(this);
        receive.setText("등록한 기기의 외부망 파일 받기");
        receive.setChecked(setup != null || RelayPreferences.receiving(this));
        fields.addView(receive, new LinearLayout.LayoutParams(-1, -2));
        if (setup != null) {
            server.setText(setup.host());
            port.setText(setup.port());
            relayKey.setText(setup.relayKey());
        }
        var status = text("", 13);
        status.setAccessibilityLiveRegion(View.ACCESSIBILITY_LIVE_REGION_POLITE);
        fields.addView(status);
        var open = button("중계 연결 파일 열기", () -> settingsFilePicker(OPEN_RELAY_FILE));
        fields.addView(open);
        var builder = new AlertDialog.Builder(this).setTitle("중계 서버 설정").setView(fields)
            .setNegativeButton("닫기", null).setPositiveButton("저장", null);
        if (stored) builder.setNeutralButton("설정 지우기", null);
        var dialog = builder.create();
        dialog.setOnShowListener(ignored -> {
            open.setOnClickListener(view -> {
                dialog.dismiss();
                settingsFilePicker(OPEN_RELAY_FILE);
            });
            dialog.getButton(AlertDialog.BUTTON_POSITIVE).setOnClickListener(view -> {
                String relayHost = server.getText().toString().trim();
                final int relayPort;
                try { relayPort = Integer.parseInt(port.getText().toString()); }
                catch (NumberFormatException invalid) { port.setError("포트를 확인하세요."); return; }
                String encoded = relayKey.getText().toString().trim();
                if (encoded.isEmpty() && (!stored || !savedHost.equals(relayHost) || savedPort != relayPort)) {
                    relayKey.setError("이 서버의 기기별 중계 키를 입력하세요.");
                    return;
                }
                boolean allowReceiving = receive.isChecked();
                saveRelay(dialog, status, () -> {
                    RelayRoute route = encoded.isEmpty() ? RelayPreferences.load(this) :
                        RelayRoute.parse(relayHost, relayPort, encoded);
                    if (route == null) throw new java.io.IOException("이 서버의 기기별 중계 키를 입력하세요.");
                    RelayPreferences.save(this, route, allowReceiving);
                    if (setup != null) {
                        var peers = directory();
                        if (peers != null) peers.rememberRelay(setup.server().key(), setup.server().name(), false);
                    }
                    return route;
                }, allowReceiving);
            });
            if (stored) dialog.getButton(AlertDialog.BUTTON_NEUTRAL).setOnClickListener(view ->
                saveRelay(dialog, status, () -> { RelayPreferences.clear(this); return null; }, false));
        });
        dialog.show();
    }

    private void saveRelay(AlertDialog dialog, TextView status, java.util.concurrent.Callable<RelayRoute> save,
                           boolean receive) {
        if (savingRelay) return;
        savingRelay = true;
        var saveButton = dialog.getButton(AlertDialog.BUTTON_POSITIVE);
        var clearButton = dialog.getButton(AlertDialog.BUTTON_NEUTRAL);
        saveButton.setEnabled(false);
        if (clearButton != null) clearButton.setEnabled(false);
        new Thread(() -> {
            try {
                RelayRoute route = save.call();
                runOnUiThread(() -> {
                    savingRelay = false;
                    var service = DeviceService.current;
                    if (service != null) service.setRelay(route, receive);
                    if (destroying || !dialog.isShowing()) return;
                    dialog.dismiss();
                    relayFeedback(route == null ? "중계 설정을 지웠습니다." : "중계 서버 설정을 저장했습니다.");
                });
            } catch (Exception failure) {
                runOnUiThread(() -> {
                    savingRelay = false;
                    if (destroying || !dialog.isShowing()) return;
                    status.setText(failure instanceof IllegalArgumentException || failure instanceof java.io.IOException ?
                        failure.getMessage() : "중계 키를 저장하거나 읽을 수 없습니다. 키를 다시 입력하세요.");
                    saveButton.setEnabled(true);
                    if (clearButton != null) clearButton.setEnabled(true);
                });
            }
        }, "FW3 relay settings").start();
    }

    private void relayFeedback(String text) {
        if (settingsScreen.getVisibility() == View.VISIBLE) {
            relayHint.setText(text);
            relayHint.setVisibility(View.VISIBLE);
        } else {
            hint.setText(text);
        }
    }

    private void registerRelayPeer(PeerDirectory.Device current) { registerRelayPeer(current, null); }

    private void registerRelayPeer(PeerDirectory.Device current, DeviceFile imported) {
        var directory = directory();
        if (directory == null) return;
        var fields = dialogFields();
        var name = edit(fields, "기기 이름");
        name.setFilters(new android.text.InputFilter[]{new android.text.InputFilter.LengthFilter(47)});
        var fingerprint = edit(fields, "상대 기기 키 (64자)");
        fingerprint.setInputType(InputType.TYPE_CLASS_TEXT | InputType.TYPE_TEXT_FLAG_NO_SUGGESTIONS);
        fingerprint.setFilters(new android.text.InputFilter[]{new android.text.InputFilter.LengthFilter(64)});
        if (current != null) {
            name.setText(current.name());
            fingerprint.setText(current.key());
            fingerprint.setKeyListener(null);
        } else if (imported != null) {
            name.setText(imported.name());
            fingerprint.setText(imported.key());
        }
        var cardActions = new LinearLayout(this);
        var save = button("내 기기 파일 저장", () -> {});
        var open = button("상대 기기 파일 열기", () -> {});
        addAction(cardActions, save, R.drawable.ic_trust);
        if (current == null) addAction(cardActions, open, R.drawable.ic_pc_screen);
        fields.addView(cardActions);
        var dialog = new AlertDialog.Builder(this).setTitle("외부망 기기 등록").setView(fields)
            .setNegativeButton("취소", null).setPositiveButton("등록", null).create();
        save.setOnClickListener(view -> {
            dialog.dismiss();
            settingsFilePicker(SAVE_DEVICE_FILE);
        });
        open.setOnClickListener(view -> {
            dialog.dismiss();
            settingsFilePicker(OPEN_DEVICE_FILE);
        });
        dialog.setOnShowListener(ignored -> dialog.getButton(AlertDialog.BUTTON_POSITIVE).setOnClickListener(view -> {
            String id = fingerprint.getText().toString().trim().toLowerCase(Locale.ROOT);
            String caption = name.getText().toString().trim();
            if (caption.isEmpty()) {
                name.setError("기기 이름을 입력하세요.");
                return;
            }
            try {
                Boolean android = imported != null && imported.key().equals(id) ? imported.android() : null;
                directory.rememberRelay(id, caption, android);
                dialog.dismiss();
                relayFeedback(caption + "을(를) 외부망 기기로 등록했습니다.");
            } catch (Exception failure) { fingerprint.setError(failure.getMessage()); }
        }));
        dialog.show();
    }

    private void chooseMobileDisplay(PeerDirectory.Device peer) {
        var options = new LinearLayout(this);
        options.setOrientation(LinearLayout.VERTICAL);
        options.setPadding(dp(24), dp(8), dp(24), 0);
        var config = getResources().getConfiguration();
        var preferences = getPreferences(MODE_PRIVATE);
        String scaleKey = "displayScale." + peer.key() + (config.smallestScreenWidthDp >= 600 ? ".wide" : ".compact");
        String resolutionKey = "displayLite." + peer.key();
        String singleKey = "displaySingle." + peer.key();
        var scales = new Spinner(this);
        var choices = new ArrayList<String>(9);
        for (int scale = 100; scale <= 300; scale += 25)
            choices.add(scale == 275 ? "275% (가까운 Windows 배율 적용)" : scale + "%");
        var adapter = new ArrayAdapter<>(this, android.R.layout.simple_spinner_item, choices);
        adapter.setDropDownViewResource(android.R.layout.simple_spinner_dropdown_item);
        scales.setAdapter(adapter);
        int defaultScale = config.smallestScreenWidthDp >= 600 ? 150 : 175;
        scales.setSelection(Math.max(0, Math.min(8, (preferences.getInt(scaleKey, defaultScale) - 100) / 25)));
        scales.setContentDescription("Windows 배율");
        options.addView(text("Windows 배율", 14));
        options.addView(scales, new LinearLayout.LayoutParams(-1, dp(48)));
        var lighter = new android.widget.CheckBox(this);
        lighter.setText("같은 비율의 가벼운 해상도");
        lighter.setChecked(preferences.getBoolean(resolutionKey, false));
        options.addView(lighter);
        var single = new android.widget.CheckBox(this);
        single.setText("단독 가상 화면");
        single.setChecked(preferences.getBoolean(singleKey, false));
        options.addView(single);
        var singleHint = text("연결 중 PC의 물리 모니터를 끄고, 연결 종료 후 원래 배치로 복구합니다.", 12);
        options.addView(singleHint);
        new AlertDialog.Builder(this).setTitle("폰에 맞춘 Windows 화면").setView(options)
            .setPositiveButton("연결", (dialog, action) -> {
                int scale = 100 + scales.getSelectedItemPosition() * 25;
                preferences.edit().putInt(scaleKey, scale).putBoolean(resolutionKey, lighter.isChecked())
                    .putBoolean(singleKey, single.isChecked()).apply();
                startSession(peer, scale, lighter.isChecked(), single.isChecked());
            }).setNegativeButton("취소", null).show();
    }

    private MobileDisplay mobileDisplay(Request target) {
        if (target.fitGameDisplay()) return gameDisplay();
        if (target.port() == REMOTE_LOGIN_PORT) {
            var bounds = getWindowManager().getCurrentWindowMetrics().getBounds();
            double factor = Math.min(1.0, Math.min(3840.0 / bounds.width(), 2160.0 / bounds.height()));
            return new MobileDisplay(Math.max(320, (int)(bounds.width() * factor) & ~1),
                Math.max(200, (int)(bounds.height() * factor) & ~1), 0);
        }
        if (target.displayScale() == 0) return new MobileDisplay(1920, 1080, 0);
        var config = getResources().getConfiguration();
        boolean unfolded = config.smallestScreenWidthDp >= 600;
        int shortSide = unfolded ? (target.lighter() ? 1386 : 1848) : (target.lighter() ? 936 : 1248);
        int longSide = unfolded ? (target.lighter() ? 1836 : 2448) : (target.lighter() ? 1478 : 1972);
        boolean landscape = config.orientation == android.content.res.Configuration.ORIENTATION_LANDSCAPE;
        return new MobileDisplay(landscape ? longSide : shortSide, landscape ? shortSide : longSide, target.displayScale());
    }

    private MobileDisplay gameDisplay() {
        boolean unfolded = getResources().getConfiguration().smallestScreenWidthDp >= 600;
        return unfolded ? new MobileDisplay(2448, 1848, 0) : new MobileDisplay(1972, 1248, 0);
    }

    private void startSession(PeerDirectory.Device peer) { startSession(peer, 0, false, false); }

    private void chooseGameHost() {
        if (identity == null || request != null || mediaSession != null || gameBrowser != null) return;
        var preferences = getPreferences(MODE_PRIVATE);
        String key = preferences.getString("gameHostKey", "");
        if (PeerDirectory.keyValid(key)) {
            try {
                showGameCatalog(Transport.lanAddress(preferences.getString("gameHost", "")), GAME_PORT, key,
                    preferences.getBoolean("fitGameDisplay", false));
                return;
            } catch (Exception ignored) {}
        }
        configureGameHost();
    }

    private void configureGameHost() {
        var fields = dialogFields();
        var address = edit(fields, "게임 PC의 사내망 IPv4 주소");
        var hostKey = edit(fields, "게임 계정의 FW3 접속 키 (64자)");
        hostKey.setInputType(InputType.TYPE_CLASS_TEXT | InputType.TYPE_TEXT_FLAG_NO_SUGGESTIONS);
        var preferences = getPreferences(MODE_PRIVATE);
        address.setText(preferences.getString("gameHost", ""));
        hostKey.setText(preferences.getString("gameHostKey", ""));
        var fit = new android.widget.CheckBox(this);
        var dimensions = gameDisplay();
        fit.setText("폰 화면에 맞춤 · " + dimensions.width() + "×" + dimensions.height());
        fit.setChecked(preferences.getBoolean("fitGameDisplay", false));
        fields.addView(fit);
        var dialog = new AlertDialog.Builder(this).setTitle("게임 PC 연결 설정").setView(fields)
            .setNegativeButton("취소", null).setPositiveButton("연결", null).create();
        dialog.setOnShowListener(ignored -> dialog.getButton(AlertDialog.BUTTON_POSITIVE).setOnClickListener(view -> {
            final InetAddress pc;
            try { pc = Transport.lanAddress(address.getText().toString().trim()); }
            catch (Exception failure) { address.setError(failure.getMessage()); return; }
            String key = hostKey.getText().toString().trim().toLowerCase(Locale.ROOT);
            if (!PeerDirectory.keyValid(key)) { hostKey.setError("게임 계정의 FW3 접속 키를 입력하세요."); return; }
            dialog.dismiss();
            preferences.edit().putString("gameHost", pc.getHostAddress()).putString("gameHostKey", key)
                .putBoolean("fitGameDisplay", fit.isChecked()).apply();
            showGameCatalog(pc, GAME_PORT, key, fit.isChecked());
        }));
        dialog.show();
    }

    private record RegisteredGame(String id, String name) {}

    private static List<RegisteredGame> readGameCatalog(byte[] bytes) throws java.io.IOException {
        var raw = java.nio.ByteBuffer.wrap(bytes);
        var text = java.nio.charset.StandardCharsets.UTF_8.newDecoder().decode(raw).toString();
        var games = new ArrayList<RegisteredGame>();
        for (String row : text.split("\n")) {
            if (row.isEmpty()) continue;
            String[] fields = row.split("\t", -1);
            if (fields.length != 2 || !fields[0].matches("[a-z0-9][a-z0-9-]{0,31}") ||
                    fields[1].isEmpty() || fields[1].length() > 80 || games.size() == 64)
                throw new java.io.IOException("PC에서 잘못된 게임 목록을 보냈습니다.");
            games.add(new RegisteredGame(fields[0], fields[1]));
        }
        return games;
    }

    private void showGameCatalog(InetAddress pc, int port, String key, boolean fitDisplay) {
        gameBrowser = new GameBrowser(pc, port, key, fitDisplay);
        gameBrowser.dialog.show();
        gameBrowser.refresh();
    }

    private void openPeerAppCatalog(PeerDirectory.Device peer) {
        if (identity == null || request != null || mediaSession != null || gameBrowser != null) return;
        try {
            showGameCatalog(Transport.lanAddress(lanPeer(peer).address()), LOCAL_APP_PORT, peer.key(),
                            getPreferences(MODE_PRIVATE).getBoolean("fitGameDisplay", false));
        } catch (Exception failure) { error("게임 실행", failure); }
    }

    private final class GameBrowser {
        final InetAddress pc;
        final int port;
        final String key;
        final boolean fitDisplay;
        final AlertDialog dialog;
        final TextView status;
        final ArrayAdapter<String> adapter;
        List<RegisteredGame> games = List.of();
        Transport loading;

        GameBrowser(InetAddress pc, int port, String key, boolean fitDisplay) {
            this.pc = pc;
            this.port = port;
            this.key = key;
            this.fitDisplay = fitDisplay;
            var fields = dialogFields();
            status = text("등록된 게임 목록을 불러오는 중…", 14);
            fields.addView(status);
            var list = new android.widget.ListView(ViewerActivity.this);
            adapter = new ArrayAdapter<>(ViewerActivity.this, android.R.layout.simple_list_item_1);
            list.setAdapter(adapter);
            list.setOnItemClickListener((parent, view, item, id) -> launch(games.get(item)));
            fields.addView(list, new LinearLayout.LayoutParams(-1, dp(210)));
            var builder = new AlertDialog.Builder(ViewerActivity.this).setTitle("게임 실행").setView(fields)
                .setPositiveButton("새로 고침", null).setNegativeButton("닫기", null);
            if (port == GAME_PORT) builder.setNeutralButton("연결 설정…", (d, which) -> configureGameHost());
            dialog = builder.create();
            dialog.setOnShowListener(d -> dialog.getButton(AlertDialog.BUTTON_POSITIVE).setOnClickListener(v -> refresh()));
            dialog.setOnDismissListener(d -> {
                if (loading != null) loading.close();
                if (gameBrowser == this) gameBrowser = null;
            });
        }

        void refresh() {
            if (gameBrowser != this || !foreground || destroying || loading != null) return;
            var transport = new Transport(identity);
            loading = transport;
            new Thread(() -> {
                try {
                    transport.open(pc, port, null, key);
                    var entries = readGameCatalog(fetchGameCatalog(transport, key));
                    runOnUiThread(() -> refreshed(entries, ""));
                } catch (Exception failure) {
                    String message = failure instanceof java.net.SocketTimeoutException || failure instanceof java.net.ConnectException ||
                        failure instanceof java.net.NoRouteToHostException ?
                        (port == LOCAL_APP_PORT ? "PC의 Transfer 실행 상태와 원격 제어 승인을 확인하세요." :
                         "별도 앱 호스트(47645)에 연결할 수 없습니다.") :
                        "게임 목록을 불러오지 못했습니다. " + failure.getMessage();
                    runOnUiThread(() -> refreshed(List.of(), message));
                } finally { transport.close(); }
            }, "FW3 game catalog").start();
        }

        void refreshed(List<RegisteredGame> entries, String failure) {
            loading = null;
            if (gameBrowser != this || !foreground || destroying) return;
            if (!games.equals(entries)) {
                games = entries;
                adapter.setNotifyOnChange(false);
                adapter.clear();
                for (var game : games) adapter.add(game.name());
                adapter.notifyDataSetChanged();
            }
            status.setText(!failure.isEmpty() ? failure : games.isEmpty() ?
                "이 PC에 등록된 게임이 없습니다." : games.size() + "개의 게임");
        }

        void launch(RegisteredGame game) {
            if (request != null || mediaSession != null) return;
            dialog.dismiss();
            resumable = false;
            retries = 0;
            retryAfter = 0;
            var preferences = getPreferences(MODE_PRIVATE);
            preferences.edit().remove("resumeSession").apply();
            int rate = preferences.getInt("gameVideoRate", GAME_RATE_20);
            showSession(new Request(pc, port, key, rate == GAME_RATE_40 ? rate : GAME_RATE_20,
                        null, 0, false, false, game.id(), fitDisplay, null, null), game.name() + " 실행 중…");
        }
    }

    private void startSession(PeerDirectory.Device peer, int displayScale, boolean lighter, boolean singleDisplay) {
        if (identity == null || request != null || mediaSession != null) return;
        preferWifiDirect(peer, direct -> openRemoteScreen(peer, displayScale, lighter, singleDisplay, direct));
    }

    private void handleDirectLoss(Request target, boolean confirm) {
        if (request != target) return;
        var peers = directory();
        var peer = peers == null ? null : peers.lanDevice(target.key());
        finishSession("Wi-Fi Direct 연결이 끊겼습니다.");
        if (peer == null || !foreground) return;
        Runnable openNormal = () -> openRemoteScreen(peer, target.displayScale(), target.lighter(), target.singleDisplay(), null);
        if (!confirm) { openNormal.run(); return; }
        new AlertDialog.Builder(this).setMessage("Wi-Fi Direct 연결이 끊겼습니다. 일반 연결로 전환할까요?")
            .setPositiveButton("전환", (dialog, which) -> openNormal.run())
            .setNegativeButton("취소", null).show();
    }

    private boolean retryInitialDirectOverLan(Request target) {
        if (request != target || target.direct() == null || resumable || !foreground || destroying) return false;
        var peers = directory();
        var peer = peers == null || !peers.paired(target.key()) ? null : peers.lanDevice(target.key());
        if (peer == null) return false;
        final InetAddress address;
        try { address = Transport.lanAddress(peer.address()); }
        catch (Exception invalid) { return false; }
        if (address.equals(target.direct().address())) return false;
        stopTransport();
        request = new Request(address, target.port(), target.key(), target.rate(), null, target.displayScale(),
            target.lighter(), target.singleDisplay(), target.gameId(), target.fitGameDisplay(), null, null);
        hint.setText("Wi-Fi Direct 응답이 없어 일반 LAN으로 연결하는 중입니다…");
        startOnSurface();
        return true;
    }

    private void directLinkQuality(int roundTripMs, boolean warn) {
        Transport session = workerSession.get();
        runOnUiThread(() -> {
            if (session == null || active != session || request == null || !streaming) return;
            if (directRoundTripMs != roundTripMs || directQualityBadge.getVisibility() != View.VISIBLE) {
                directRoundTripMs = roundTripMs;
                directQualityBadge.setText(directQualityText());
                directQualityBadge.setContentDescription("Wi-Fi Direct 연결 품질 " +
                    (roundTripMs < 0 ? "측정 중" : roundTripMs + "밀리초"));
                directQualityBadge.setVisibility(View.VISIBLE);
            }
            if (!warn || !foreground) return;
            Request target = request;
            var peers = directory();
            var peer = peers == null ? null : peers.lanDevice(target.key());
            if (peer == null || (!peer.online() && savedRelay(peer) == null)) return;
            new AlertDialog.Builder(this).setMessage("Wi-Fi Direct 응답이 느립니다. 일반 연결로 전환할까요?")
                .setPositiveButton("전환", (dialog, which) -> {
                    if (request == target) handleDirectLoss(target, false);
                })
                .setNegativeButton("취소", null).show();
        });
    }

    private String directQualityText() {
        int rtt = directRoundTripMs;
        return rtt < 0 ? "—" : (rtt >= 100 ? "▂··" : rtt >= 40 ? "▂▄·" : "▂▄▆") + " " + rtt + " ms";
    }

    private void openRemoteScreen(PeerDirectory.Device peer, int displayScale, boolean lighter, boolean singleDisplay,
                                  WifiDirectLink.Route direct) {
        if (identity == null || request != null || mediaSession != null) return;
        final InetAddress pc;
        final RelayRoute route = direct == null ? savedRelay(peer) : null;
        try { pc = direct == null ? fallbackAddress(peer, route, null) : null; }
        catch (Exception problem) { error("접속", problem); return; }
        int port = getIntent().getIntExtra("port", 47640);
        if (port < 1 || port > 65535) port = 47640;
        int choice = rateInput.getSelectedItemPosition();
        resumable = false;
        retries = 0;
        retryAfter = 0;
        var preferences = getPreferences(MODE_PRIVATE).edit().remove("resumeSession").putInt("rate", choice);
        if (pc != null) preferences.putString("host", pc.getHostAddress()).putString("hostKey", peer.key());
        preferences.apply();
        var peers = directory();
        var directAddress = direct == null || peers == null ? null : peers.wifiDirectLinkLocal(peer.key());
        showSession(new Request(pc, port, peer.key(), RATES[choice], route, displayScale, lighter, singleDisplay,
                                null, false, direct, directAddress),
            peer.name() + "에 연결하고 있습니다…");
    }

    private void showSession(Request target, String message) {
        showPeerSettings(false);
        request = target;
        remoteScale = 0;
        hint.setText(message);
        getWindow().addFlags(WindowManager.LayoutParams.FLAG_KEEP_SCREEN_ON);
        setVolumeControlStream(AudioManager.STREAM_MUSIC);
        videoArea.setVisibility(View.VISIBLE);
        if (Build.VERSION.SDK_INT >= 33) getOnBackInvokedDispatcher().registerOnBackInvokedCallback(
            android.window.OnBackInvokedDispatcher.PRIORITY_DEFAULT, viewerBack);
        centerCursor();
        applyFullScreen();
        fitVideo();
        startOnSurface();
    }

    private String inputLabel() { return "입력 방식 · " + INPUT_LABELS[virtualMouse ? 1 : 0]; }

    private void chooseInputMode() {
        var dialog = new AlertDialog.Builder(this).setTitle("원격 화면 입력 방식")
            .setSingleChoiceItems(INPUT_LABELS, virtualMouse ? 1 : 0, (choice, index) -> {
                cancelTouch();
                virtualMouse = index == 1;
                getPreferences(MODE_PRIVATE).edit().putBoolean(INPUT_MODE, virtualMouse).apply();
                inputOption.setText(inputLabel());
                centerCursor();
                cursor.setVisibility(streaming && virtualMouse ? View.VISIBLE : View.GONE);
                choice.dismiss();
            }).setNegativeButton("취소", null).create();
        if (request != null) showViewerDialog(dialog);
        else dialog.show();
    }

    private void showRemoteMenu() {
        if (request == null || remoteMenu != null) return;
        cancelTouch();
        String title = remoteScale == 0 ? "원격 화면" : remoteWidth + "×" + remoteHeight + " · " + remoteScale + "%";
        if (active != null && active.isWifiDirect()) title += " · Direct 접속 " + directQualityText();
        boolean game = request.gameId() != null;
        var items = new ArrayList<>(List.of(fullScreen ? "전체화면 해제" : "전체화면"));
        if (!game) items.add(inputLabel());
        boolean offersAudio = remoteAudioSupported;
        if (offersAudio) items.add(remoteAudioEnabled ? "소리 끄기" : "소리 켜기");
        int bufferItem = timedPlayback ? items.size() : -1;
        if (timedPlayback) items.add("화면 버퍼 · " + videoBufferMs + " ms");
        int gameRateItem = activeGameRate != 0 ? items.size() : -1;
        if (activeGameRate != 0) items.add("영상 비트레이트 · " + (activeGameRate / 4) + " Mbps");
        items.add("연결 끊기");
        showViewerDialog(new AlertDialog.Builder(this).setTitle(title)
            .setItems(items.toArray(new String[0]),
                (dialog, item) -> {
                    if (item == 0) {
                        fullScreen = !fullScreen;
                        getPreferences(MODE_PRIVATE).edit().putBoolean(FULL_SCREEN, fullScreen).apply();
                        applyFullScreen();
                    } else if (!game && item == 1) chooseInputMode();
                    else if (offersAudio && item == (game ? 1 : 2)) {
                        remoteAudioEnabled = !remoteAudioEnabled;
                        getPreferences(MODE_PRIVATE).edit().putBoolean(REMOTE_AUDIO, remoteAudioEnabled).apply();
                        sendAudioPreference();
                    }
                    else if (item == bufferItem) chooseVideoBuffer();
                    else if (item == gameRateItem) chooseGameRate();
                    else finishSession("연결을 닫았습니다.");
                }).setNegativeButton("닫기", null).create());
    }

    private void showLoginKeyboard() {
        var connection = sender;
        if (!streaming || connection == null || remoteMenu != null || request == null ||
                request.port() != REMOTE_LOGIN_PORT) return;
        cancelTouch();
        var container = new LinearLayout(this);
        container.setPadding(dp(24), dp(8), dp(24), 0);
        var text = new EditText(this);
        text.setSingleLine(true);
        text.setHint("입력할 내용");
        text.setInputType(InputType.TYPE_CLASS_TEXT | InputType.TYPE_TEXT_VARIATION_PASSWORD |
            InputType.TYPE_TEXT_FLAG_NO_SUGGESTIONS);
        text.setImeOptions(android.view.inputmethod.EditorInfo.IME_ACTION_GO |
            android.view.inputmethod.EditorInfo.IME_FLAG_NO_PERSONALIZED_LEARNING);
        text.setImportantForAutofill(View.IMPORTANT_FOR_AUTOFILL_NO);
        text.setSaveEnabled(false);
        container.addView(text, new LinearLayout.LayoutParams(-1, -2));
        var dialog = new AlertDialog.Builder(this).setTitle("원격 키보드").setView(container)
            .setPositiveButton("입력 및 Enter", null).setNeutralButton("입력", null)
            .setNegativeButton("취소", null).create();
        java.util.function.Consumer<Boolean> submit = enter -> {
            if (sender != connection || !streaming) { dialog.dismiss(); return; }
            var utf8 = java.nio.charset.StandardCharsets.UTF_8.encode(java.nio.CharBuffer.wrap(text.getText()));
            try {
                int length = utf8.remaining() + 1;
                if (length > 1024) { text.setError("입력 길이를 줄여주세요."); return; }
                if (length == 1 && !enter) return;
                byte[] packet = new byte[5 + length];
                packet[0] = LINUX_TEXT;
                packet[1] = (byte)length;
                packet[2] = (byte)(length >> 8);
                packet[5] = (byte)(enter ? 1 : 0);
                utf8.get(packet, 6, length - 1);
                connection.send(packet);
                text.getText().clear();
                dialog.dismiss();
            } finally {
                if (utf8.hasArray()) java.util.Arrays.fill(utf8.array(), (byte)0);
            }
        };
        text.setOnEditorActionListener((view, action, event) -> {
            if (action != android.view.inputmethod.EditorInfo.IME_ACTION_GO) return false;
            submit.accept(true);
            return true;
        });
        dialog.getWindow().addFlags(WindowManager.LayoutParams.FLAG_SECURE);
        dialog.getWindow().setSoftInputMode(WindowManager.LayoutParams.SOFT_INPUT_STATE_ALWAYS_VISIBLE |
            WindowManager.LayoutParams.SOFT_INPUT_ADJUST_RESIZE);
        dialog.setOnShowListener(ignored -> {
            dialog.getButton(AlertDialog.BUTTON_POSITIVE).setOnClickListener(button -> submit.accept(true));
            dialog.getButton(AlertDialog.BUTTON_NEUTRAL).setOnClickListener(button -> submit.accept(false));
            text.requestFocus();
            text.post(() -> ((android.view.inputmethod.InputMethodManager)getSystemService(INPUT_METHOD_SERVICE))
                .showSoftInput(text, android.view.inputmethod.InputMethodManager.SHOW_IMPLICIT));
        });
        showViewerDialog(dialog);
    }

    private void chooseGameRate() {
        if (gameRatePending || sender == null) return;
        showViewerDialog(new AlertDialog.Builder(this).setTitle("영상 비트레이트")
            .setSingleChoiceItems(new String[]{"20 Mbps", "40 Mbps"}, activeGameRate == GAME_RATE_40 ? 1 : 0,
                (dialog, item) -> {
                    int rate = item == 1 ? GAME_RATE_40 : GAME_RATE_20;
                    if (sender != null && activeGameRate != rate) {
                        gameRatePending = true;
                        sender.send(new byte[]{VIDEO_RATE, 1, 0, 0, 0, (byte)rate});
                    }
                    dialog.dismiss();
                }).setNegativeButton("취소", null).create());
    }

    private void chooseVideoBuffer() {
        showViewerDialog(new AlertDialog.Builder(this).setTitle("화면 버퍼")
            .setSingleChoiceItems(new String[]{"0 ms", "25 ms", "50 ms", "75 ms", "100 ms"}, videoBufferMs / 25,
                (dialog, item) -> {
                    videoBufferMs = item * 25;
                    getPreferences(MODE_PRIVATE).edit().putInt(VIDEO_BUFFER, videoBufferMs).apply();
                    dialog.dismiss();
                }).setNegativeButton("취소", null).create());
    }

    private int videoBufferBudget() { return videoBufferMs; }

    private void showViewerDialog(AlertDialog dialog) {
        remoteMenu = dialog;
        dialog.setOnDismissListener(closed -> {
            if (remoteMenu == dialog) remoteMenu = null;
            applyFullScreen();
        });
        dialog.show();
    }

    private void applyFullScreen() {
        var controller = getWindow().getInsetsController();
        if (controller == null) return;
        if (fullScreen && request != null) {
            controller.setSystemBarsBehavior(WindowInsetsController.BEHAVIOR_SHOW_TRANSIENT_BARS_BY_SWIPE);
            controller.hide(WindowInsets.Type.systemBars());
        } else controller.show(WindowInsets.Type.systemBars());
    }

    @Override public void onWindowFocusChanged(boolean hasFocus) {
        super.onWindowFocusChanged(hasFocus);
        if (!hasFocus) releaseRemoteInput();
        if (hasFocus && request != null) applyFullScreen();
    }

    private void startMediaRemote(PeerDirectory.Device peer) {
        if (identity == null || request != null || mediaSession != null || !foreground || destroying) return;
        preferWifiDirect(peer, direct -> openMediaRemote(peer, direct));
    }

    private void openMediaRemote(PeerDirectory.Device peer, WifiDirectLink.Route direct) {
        if (identity == null || request != null || mediaSession != null || destroying) return;
        final InetAddress address;
        try { address = fallbackAddress(peer, null, direct); }
        catch (Exception failure) { error("리모컨 연결", failure); return; }
        var transport = new Transport(identity);
        transport.setWifiDirectRoute(direct);
        mediaSession = new Session(transport);
        mediaHost = peer.name();
        mediaPanel = new MediaRemotePanel(this, mediaHost, key -> {
            if (mediaSession != null && mediaReady) mediaSession.send(new byte[]{MEDIA_KEY, 1, 0, 0, 0, (byte)key});
        }, () -> closeMediaRemote("리모컨 연결을 닫았습니다."));
        mediaScreen = page(mediaPanel, () -> MediaRemotePanel.hasExpandedScreen(this) ? Integer.MAX_VALUE : dp(620));
        mediaScreen.setFillViewport(true);
        mediaScreen.setBackgroundColor(MediaRemotePanel.BACKGROUND);
        homeScreen.setVisibility(View.GONE);
        getWindow().addFlags(WindowManager.LayoutParams.FLAG_KEEP_SCREEN_ON);
        if (Build.VERSION.SDK_INT >= 33) {
            mediaBack = () -> closeMediaRemote("리모컨 연결을 닫았습니다.");
            getOnBackInvokedDispatcher().registerOnBackInvokedCallback(
                android.window.OnBackInvokedDispatcher.PRIORITY_DEFAULT, mediaBack);
        }
        new Thread(() -> {
            String outcome;
            try {
                if (address != null) try { announceTo(address); } catch (Exception ignored) {}
                transport.openPreferred(address, 47640, null, peer.key());
                outcome = runController(transport, peer.key());
            } catch (Exception failure) { outcome = failure.getMessage(); }
            finally { transport.close(); }
            final String result = outcome;
            runOnUiThread(() -> {
                if (mediaSession == null || mediaSession.transport != transport) return;
                closeMediaRemote(mediaReady
                    ? "리모컨 연결이 종료됐습니다."
                    : "리모컨 연결 실패 · " + (result == null ? "PC에 연결하지 못했습니다." : result) +
                        " PC에서 FW3를 업데이트하고 이 폰의 원격 제어를 허용하세요.");
            });
        }, "FW3 media remote").start();
    }

    // Called by the authenticated control reader after the PC accepts the session.
    private void controllerOpened(Transport transport) {
        runOnUiThread(() -> {
            if (mediaSession == null || mediaSession.transport != transport) return;
            mediaReady = true;
            mediaPanel.connected(mediaHost);
            mediaSession.start();
        });
    }

    private void closeMediaRemote(String message) {
        if (mediaSession == null) return;
        mediaSession.close();
        mediaSession = null;
        mediaReady = false;
        root.removeView(mediaScreen);
        mediaScreen = null;
        mediaPanel = null;
        if (Build.VERSION.SDK_INT >= 33 && mediaBack != null) {
            getOnBackInvokedDispatcher().unregisterOnBackInvokedCallback(mediaBack);
            mediaBack = null;
        }
        homeScreen.setVisibility(View.VISIBLE);
        hint.setText(message);
        getWindow().clearFlags(WindowManager.LayoutParams.FLAG_KEEP_SCREEN_ON);
    }

    private void startOnSurface() {
        Request target = request;
        if (target == null || active != null || !foreground || destroying) return;
        root.removeCallbacks(startVideoRetry);
        long remaining = retryAfter - SystemClock.uptimeMillis();
        if (remaining > 0) {
            root.postDelayed(startVideoRetry, remaining);
            return;
        }
        Surface surface = video.getHolder().getSurface();
        if (!surface.isValid()) return;
        surface.setFrameRate(60, Surface.FRAME_RATE_COMPATIBILITY_FIXED_SOURCE);
        final var display = mobileDisplay(target);
        activeMobileDisplay = display;
        var transport = new Transport(identity);
        if (target.direct() != null) transport.setWifiDirectRoute(target.direct());
        active = transport;
        sender = new Session(transport);
        new Thread(() -> {
            try {
                if (target.address() != null && target.gameId() == null) {
                    try { announceTo(target.address()); } catch (Exception ignored) {}
                }
                if (target.direct() != null) transport.openWifiDirect(target.direct(), target.directLinkLocal(), target.port());
                else transport.openPreferred(target.address(), target.port(), target.relay(), target.key());
                workerSession.set(transport);
                String result = runViewer(transport, surface, target.key(), target.rate(), display.width(),
                    display.height(), display.scale(), target.singleDisplay(), target.gameId());
                runOnUiThread(() -> sessionEnded(transport, result));
            } catch (Transport.RouteUnavailable unavailable) {
                runOnUiThread(() -> {
                    if (active == transport && !retryInitialDirectOverLan(target))
                        sessionEnded(transport, unavailable.getMessage());
                });
            } catch (Exception problem) {
                if (target.direct() != null) android.util.Log.w("FW3Direct", "Direct video connection failed", problem);
                runOnUiThread(() -> sessionEnded(transport, problem.getMessage()));
            } finally { workerSession.remove(); transport.close(); }
        }, "FW3 video").start();
    }

    // Native code calls these on its reader thread. UI updates also confirm the same session is active.
    private void streamOpened(int width, int height, int appliedScale, boolean timed, boolean offersAudio) {
        Transport session = workerSession.get();
        runOnUiThread(() -> {
            if (session == null || active != session) return;
            timedPlayback = timed;
            remoteAudioSupported = offersAudio;
            activeGameRate = 0;
            gameRatePending = false;
            remoteWidth = width; remoteHeight = height;
            remoteScale = appliedScale;
            hint.setText(session.connectionPath() + " · 화면 연결됨");
            fitVideo();
            sender.start();
            sendAudioPreference();
        });
    }

    private void remoteInputChanged(int status) {
        Transport session = workerSession.get();
        runOnUiThread(() -> {
            if (session == null || active != session) return;
            String notice = switch (status) {
                case 1 -> request != null && request.gameId() != null ?
                    "원격 입력 대기 중 · 호스트에서 실행한 앱에 포커스를 주세요." :
                    "원격 입력 대기 중 · PC의 Windows 승인 또는 잠금 상태를 확인하세요.";
                case 2 -> "원격 입력 제한 · PC에서 관리자 원격 제어를 켜세요.";
                case 3 -> "호스트가 원격 입력을 제한했습니다.";
                default -> "";
            };
            remoteInputNotice.setText(notice);
            remoteInputNotice.setVisibility(notice.isEmpty() ? View.GONE : View.VISIBLE);
        });
    }

    private void gameVideoRateChanged(int rate) {
        Transport session = workerSession.get();
        runOnUiThread(() -> {
            if (session == null || active != session || request == null || request.gameId() == null) return;
            activeGameRate = rate;
            gameRatePending = false;
            getPreferences(MODE_PRIVATE).edit().putInt("gameVideoRate", rate).apply();
        });
    }

    private void sendAudioPreference() {
        if (remoteAudioSupported && sender != null)
            sender.send(new byte[]{AUDIO_CONTROL, 1, 0, 0, 0, (byte)(remoteAudioEnabled ? 1 : 0)});
    }

    private void gamepadChanged(boolean available) {
        Transport session = workerSession.get();
        runOnUiThread(() -> {
            if (session == null || active != session || request == null || request.gameId() == null) return;
            root.removeCallbacks(repeatGamepad);
            if (gamepad != null) gamepad.reset();
            final Session owner = sender;
            gamepad = available && owner != null ? new GamepadInput(owner::send) : null;
            if (gamepad != null) root.postDelayed(repeatGamepad, 250);
            hint.setText(available ? "게임패드를 사용할 수 있습니다." : "이 게임 호스트에서 패드 입력을 사용할 수 없습니다.");
        });
    }

    @Override public boolean dispatchKeyEvent(KeyEvent event) {
        if (gamepad != null && foreground && hasWindowFocus() && remoteMenu == null && gamepad.key(event)) return true;
        if (desktopInputActive() && event.isFromSource(InputDevice.SOURCE_KEYBOARD) &&
                (event.getAction() == KeyEvent.ACTION_DOWN || event.getAction() == KeyEvent.ACTION_UP)) {
            int scan = desktopScanCode(event.getScanCode());
            if (scan != 0) {
                sender.sendTouch(new byte[]{KEY, 3, 0, 0, 0, (byte)scan, (byte)(scan >> 8),
                    (byte)(event.getAction() == KeyEvent.ACTION_DOWN ? 1 : 0)}, false);
                return true;
            }
        }
        return super.dispatchKeyEvent(event);
    }

    private static int desktopScanCode(int evdev) {
        // Common Linux input codes match the PC set-1 scan codes. Extended keys need E0.
        if ((evdev >= 1 && evdev <= 83) || (evdev >= 86 && evdev <= 88)) return evdev;
        return switch (evdev) {
            case 96 -> 0x11c;  // keypad Enter
            case 97 -> 0x11d;  // right Ctrl
            case 98 -> 0x135;  // keypad divide
            case 99 -> 0x137;  // Print Screen
            case 100 -> 0x138; // right Alt
            case 102 -> 0x147; // Home
            case 103 -> 0x148; // Up
            case 104 -> 0x149; // Page Up
            case 105 -> 0x14b; // Left
            case 106 -> 0x14d; // Right
            case 107 -> 0x14f; // End
            case 108 -> 0x150; // Down
            case 109 -> 0x151; // Page Down
            case 110 -> 0x152; // Insert
            case 111 -> 0x153; // Delete
            case 125 -> 0x15b; // left Meta
            case 126 -> 0x15c; // right Meta
            case 127, 139 -> 0x15d; // Menu
            default -> 0;
        };
    }

    private boolean desktopInputActive() {
        return streaming && sender != null && foreground && hasWindowFocus() && remoteMenu == null &&
            request != null;
    }

    @Override public boolean dispatchTouchEvent(MotionEvent event) {
        if (sendMouse(event)) return true;
        return super.dispatchTouchEvent(event);
    }

    @Override public boolean dispatchGenericMotionEvent(MotionEvent event) {
        if (gamepad != null && foreground && hasWindowFocus() && remoteMenu == null && gamepad.motion(event)) return true;
        if (sendMouse(event)) return true;
        return super.dispatchGenericMotionEvent(event);
    }

    private boolean sendMouse(MotionEvent event) {
        if (!desktopInputActive() || !event.isFromSource(InputDevice.SOURCE_MOUSE)) return false;
        int action = event.getActionMasked();
        if (action == MotionEvent.ACTION_CANCEL) {
            if (mouseButtons == 0) return false;
            releaseRemoteInput();
            return true;
        }
        if (action != MotionEvent.ACTION_HOVER_MOVE && action != MotionEvent.ACTION_HOVER_ENTER &&
                action != MotionEvent.ACTION_MOVE && action != MotionEvent.ACTION_DOWN &&
                action != MotionEvent.ACTION_UP && action != MotionEvent.ACTION_BUTTON_PRESS &&
                action != MotionEvent.ACTION_BUTTON_RELEASE && action != MotionEvent.ACTION_SCROLL) return false;
        int width = video.getWidth(), height = video.getHeight();
        if (width < 2 || height < 2) return false;
        if (mouseButtons == 0 && loginKeyboard.isShown()) {
            loginKeyboard.getLocationInWindow(videoLocation);
            float x = event.getX() - videoLocation[0], y = event.getY() - videoLocation[1];
            if (x >= 0 && x < loginKeyboard.getWidth() && y >= 0 && y < loginKeyboard.getHeight()) return false;
        }
        video.getLocationInWindow(videoLocation);
        float localX = event.getX() - videoLocation[0], localY = event.getY() - videoLocation[1];
        if (mouseButtons == 0 && (localX < 0 || localY < 0 || localX >= width || localY >= height)) return false;
        int x = Math.max(0, Math.min(65535, Math.round(localX * 65535 / (width - 1))));
        int y = Math.max(0, Math.min(65535, Math.round(localY * 65535 / (height - 1))));
        if (virtualMouse) cursor.moveTo(x, y);
        var position = inputPacket(INPUT_MOVE, x, y, remoteWidth, remoteHeight, 0);
        int pressed = event.getButtonState();
        int changed = pressed ^ mouseButtons;
        if (changed == 0 && action != MotionEvent.ACTION_SCROLL) {
            sender.sendTouch(position, true);
            return true;
        }
        var packet = new java.io.ByteArrayOutputStream(position.length + 5 * 7 + 2 * 8);
        packet.write(position, 0, position.length);
        for (int i = 0; i < MOUSE_BUTTONS.length; ++i) {
            int mask = MOUSE_BUTTONS[i];
            if ((changed & mask) != 0)
                packet.write(new byte[]{MOUSE_BUTTON, 2, 0, 0, 0, (byte)i, (byte)((pressed & mask) == 0 ? 0 : 1)}, 0, 7);
        }
        mouseButtons = pressed;
        if (action == MotionEvent.ACTION_SCROLL) {
            for (int axis = 0; axis < 2; ++axis) {
                int delta = Math.max(-32768, Math.min(32767, Math.round(120 * event.getAxisValue(axis == 0 ?
                    MotionEvent.AXIS_VSCROLL : MotionEvent.AXIS_HSCROLL))));
                if (delta != 0) packet.write(new byte[]{MOUSE_WHEEL, 3, 0, 0, 0,
                    (byte)delta, (byte)(delta >> 8), (byte)axis}, 0, 8);
            }
        }
        sender.sendTouch(packet.toByteArray(), false);
        return true;
    }

    private void firstFrame(Transport session) {
        runOnUiThread(() -> {
            if (session == null || active != session) return;
            streaming = true;
            boolean game = request != null && request.gameId() != null;
            cursor.setVisibility(virtualMouse ? View.VISIBLE : View.GONE);
            boolean linuxLogin = request != null && request.port() == REMOTE_LOGIN_PORT;
            loginKeyboard.setVisibility(linuxLogin ? View.VISIBLE : View.GONE);
            resumable = !game && !linuxLogin;
            getPreferences(MODE_PRIVATE).edit().putBoolean("resumeSession",
                resumable && request != null && request.displayScale() == 0 &&
                (session.isWifiDirect() || session.connectionPath().equals("LAN"))).apply();
            root.removeCallbacks(resetStableRetries);
            root.postDelayed(resetStableRetries, 10_000);
            ((View)form.getParent()).setVisibility(View.GONE);
        });
    }
    private void sessionEnded(Transport transport, String message) {
        if (active != transport) return;
        Request target = request;
        if (target.direct() != null && !target.direct().equals(wifiDirectRoute)) {
            handleDirectLoss(target, resumable);
            return;
        }
        boolean canRelay = target.relay() != null;
        if (!resumable || retries >= (canRelay ? RELAY_RETRY_MS.length : 3)) {
            finishSession(!resumable && target.direct() == null && target.displayScale() != 0 ?
                (message == null ? "" : message + " · ") + "PC의 FW3 버전과 가상 모니터 설치를 확인하세요." : message);
            return;
        }
        int delay = canRelay ? RELAY_RETRY_MS[retries] : 350 << retries;
        retries++;
        retryAfter = SystemClock.uptimeMillis() + delay;
        stopTransport();
        showReconnect();
        root.postDelayed(startVideoRetry, delay);
    }
    private void showReconnect() {
        hint.setText("원격 화면에 다시 연결하고 있습니다…");
        ((View)form.getParent()).setVisibility(View.VISIBLE);
    }
    private void fitVideo() {
        int w = videoArea.getWidth(), h = videoArea.getHeight();
        if (w == 0 || h == 0) return;
        if ((long)w * remoteHeight > (long)h * remoteWidth) w = h * remoteWidth / remoteHeight;
        else h = w * remoteHeight / remoteWidth;
        var size = (FrameLayout.LayoutParams)video.getLayoutParams();
        if (size.width != w || size.height != h) {
            size.width = w; size.height = h;
            video.setLayoutParams(size);
            cursor.setLayoutParams(new FrameLayout.LayoutParams(w, h, Gravity.CENTER));
        }
    }

    private boolean touch(MotionEvent motion) {
        if (request == null) return false;
        int action = motion.getActionMasked();
        if (action == MotionEvent.ACTION_DOWN) pointer = motion.getPointerId(0);
        int finger = motion.findPointerIndex(pointer);
        if (finger >= 0) {
            touchX = motion.getX(finger) - video.getLeft();
            touchY = motion.getY(finger) - video.getTop();
            if (motion.getPointerCount() == 2) {
                secondX = motion.getX(1 - finger) - video.getLeft();
                secondY = motion.getY(1 - finger) - video.getTop();
            }
        }
        if (action == MotionEvent.ACTION_DOWN) {
            root.removeCallbacks(hold);
            if (streaming) root.postDelayed(hold, ViewConfiguration.getLongPressTimeout());
        } else if (action == MotionEvent.ACTION_CANCEL || action == MotionEvent.ACTION_UP ||
                   action == MotionEvent.ACTION_POINTER_DOWN) {
            root.removeCallbacks(hold);
        }
        applyTouch(action, motion.getPointerCount(), motion.getEventTime());
        if (action == MotionEvent.ACTION_UP || action == MotionEvent.ACTION_CANCEL) pointer = -1;
        return true;
    }

    private boolean applyTouch(int action, int fingers, long time) {
        if (touchInput == 0) return false;
        long result = updateTouchInput(touchInput, action, fingers, touchX, touchY, secondX, secondY,
            video.getWidth(), video.getHeight(),
            touchSlop, virtualMouse, time);
        int packed = (int)(result >> 32);
        int command = (byte)packed;
        int x = (int)(result >>> 16) & 65535;
        int y = (int)result & 65535;
        if (virtualMouse) cursor.moveTo(x, y);
        if (command == INPUT_MENU) {
            if (streaming && sender != null) sender.releaseInput(inputPacket(INPUT_RELEASE, 0, 0, 0, 0, 0));
            showRemoteMenu();
        } else if (command >= 0 && streaming && sender != null) {
            var packet = inputPacket(command, x, y, remoteWidth, remoteHeight, command == INPUT_WHEEL ? packed >> 8 : 0);
            if (command == INPUT_RELEASE && action == MotionEvent.ACTION_CANCEL) {
                sender.releaseInput(packet);
                return true;
            }
            sender.sendTouch(packet, command == INPUT_MOVE);
        }
        return false;
    }

    private boolean cancelTouch() {
        root.removeCallbacks(hold);
        pointer = -1;
        return applyTouch(MotionEvent.ACTION_CANCEL, 0, SystemClock.uptimeMillis());
    }

    private void releaseRemoteInput() {
        if (request == null) return;
        mouseButtons = 0;
        if (gamepad != null) gamepad.resetForFocusLoss();
        boolean releasedTouch = cancelTouch();
        if (!releasedTouch && streaming && sender != null)
            sender.releaseInput(inputPacket(INPUT_RELEASE, 0, 0, 0, 0, 0));
    }

    private void centerCursor() {
        centerTouchInput(touchInput);
        cursor.moveTo(32768, 32768);
    }

    private final class RemoteCursor extends View {
        private final Paint paint = new Paint(Paint.ANTI_ALIAS_FLAG);
        private final Path arrow = new Path();
        private int x = 32768, y = 32768;

        RemoteCursor() {
            super(ViewerActivity.this);
            arrow.moveTo(1, 1);
            arrow.lineTo(1, 21);
            arrow.lineTo(6, 16);
            arrow.lineTo(10, 24);
            arrow.lineTo(14, 22);
            arrow.lineTo(10, 14);
            arrow.lineTo(17, 14);
            arrow.close();
            setImportantForAccessibility(View.IMPORTANT_FOR_ACCESSIBILITY_NO);
        }

        void moveTo(int newX, int newY) {
            if (x == newX && y == newY) return;
            x = newX; y = newY;
            invalidate();
        }

        @Override protected void onDraw(Canvas canvas) {
            canvas.save();
            canvas.translate(x * (getWidth() - 1) / 65535f, y * (getHeight() - 1) / 65535f);
            float scale = dp(20) / 24f;
            canvas.scale(scale, scale);
            paint.setColor(Color.BLACK);
            paint.setStyle(Paint.Style.STROKE);
            paint.setStrokeWidth(2);
            canvas.drawPath(arrow, paint);
            paint.setColor(Color.WHITE);
            paint.setStyle(Paint.Style.FILL);
            canvas.drawPath(arrow, paint);
            canvas.restore();
        }
    }

    private byte[] inputPacket(int action, int x, int y, int width, int height, int wheelDelta) {
        var display = activeMobileDisplay;
        return makeInputPacket(action, x, y, width, height,
            display == null ? 1920 : display.width(), display == null ? 1080 : display.height(), wheelDelta);
    }

    @Override public void onConfigurationChanged(android.content.res.Configuration config) {
        super.onConfigurationChanged(config);
        touchSlop = ViewConfiguration.get(this).getScaledTouchSlop();
        root.removeCallbacks(applyDisplayChange);
        if (request != null && request.displayScale() != 0) root.postDelayed(applyDisplayChange, 220);
    }

    private void reconnectForDisplayChange() {
        var target = request;
        if (target == null || target.displayScale() == 0 || !foreground || mobileDisplay(target).equals(activeMobileDisplay)) return;
        retries = 0;
        retryAfter = SystemClock.uptimeMillis() + 350;
        stopTransport();
        showReconnect();
        root.postDelayed(startVideoRetry, 350);
    }
    private void stopTransport() {
        cancelTouch();
        mouseButtons = 0;
        root.removeCallbacks(repeatGamepad);
        root.removeCallbacks(startVideoRetry);
        root.removeCallbacks(applyDisplayChange);
        root.removeCallbacks(resetStableRetries);
        if (gamepad != null) {
            gamepad.reset();
            gamepad = null;
        }
        streaming = false;
        directRoundTripMs = -1;
        directQualityBadge.setVisibility(View.GONE);
        remoteInputNotice.setVisibility(View.GONE);
        loginKeyboard.setVisibility(View.GONE);
        remoteAudioSupported = false;
        cursor.setVisibility(View.GONE);
        active = null;
        if (sender != null) { sender.close(); sender = null; }
    }
    private void finishSession(String message) {
        request = null;
        setVolumeControlStream(AudioManager.USE_DEFAULT_STREAM_TYPE);
        if (Build.VERSION.SDK_INT >= 33) getOnBackInvokedDispatcher().unregisterOnBackInvokedCallback(viewerBack);
        if (remoteMenu != null) remoteMenu.dismiss();
        applyFullScreen();
        retryAfter = 0;
        getPreferences(MODE_PRIVATE).edit().remove("resumeSession").apply();
        stopTransport();
        videoArea.setVisibility(View.INVISIBLE);
        ((View)form.getParent()).setVisibility(View.VISIBLE);
        hint.setText(message == null || message.isEmpty() ? "연결을 닫았습니다." : message);
        getWindow().clearFlags(WindowManager.LayoutParams.FLAG_KEEP_SCREEN_ON);
    }
    private void message(String text) {
        (settingsScreen.getVisibility() == View.VISIBLE ? settingsHint : hint).setText(text);
    }
    private void error(String stage, Exception error) { message(stage + " · " + error.getMessage()); }

    @Override public void surfaceCreated(SurfaceHolder holder) { startOnSurface(); }
    @Override public void surfaceChanged(SurfaceHolder holder, int format, int width, int height) { startOnSurface(); }
    @Override public void surfaceDestroyed(SurfaceHolder holder) {
        if (request == null) return;
        stopTransport();
        showReconnect();
    }
    @Override protected void onStart() {
        super.onStart();
        var changes = new IntentFilter(RemoteHost.STATE_CHANGED);
        changes.addAction(DeviceService.UPDATE);
        if (Build.VERSION.SDK_INT >= 33) registerReceiver(shareState, changes, Context.RECEIVER_NOT_EXPORTED);
        else registerReceiver(shareState, changes);
        updateShareButton();
        if (DeviceService.current == null) {
            try { startForegroundService(new Intent(this, DeviceService.class)); }
            catch (RuntimeException failure) { error("주변 기기", failure); }
        }
        updateDeviceState();
    }
    @Override protected void onStop() {
        if (request != null) {
            stopTransport();
            showReconnect();
        }
        unregisterReceiver(shareState);
        super.onStop();
    }
    @Override protected void onResume() {
        super.onResume();
        foreground = true;
        applyFullScreen();
        DeviceService.showIn(this);
        queueTransferUi(INCOMING_TRANSFER | OUTGOING_TRANSFER);
        resumeWifiDirect();
        startOnSurface();
        if (Build.VERSION.SDK_INT >= 33 && !askingNotificationPermission &&
            !getPreferences(MODE_PRIVATE).getBoolean(NOTIFICATION_PERMISSION_ANSWERED, false) &&
            checkSelfPermission(android.Manifest.permission.POST_NOTIFICATIONS) != android.content.pm.PackageManager.PERMISSION_GRANTED) {
            askingNotificationPermission = true;
            requestPermissions(new String[]{android.Manifest.permission.POST_NOTIFICATIONS}, NOTIFICATION_PERMISSION);
        } else {
            var peers = directory();
            if (peers != null) maybeRequestWifiDirectPermission(peers);
        }
    }
    @Override public void onRequestPermissionsResult(int request, String[] permissions, int[] results) {
        super.onRequestPermissionsResult(request, permissions, results);
        if (request == NOTIFICATION_PERMISSION && results.length != 0) {
            getPreferences(MODE_PRIVATE).edit().putBoolean(NOTIFICATION_PERMISSION_ANSWERED, true).apply();
            askingNotificationPermission = false;
            var peers = directory();
            if (peers != null) maybeRequestWifiDirectPermission(peers);
        }
        if (request == WIFI_DIRECT_PERMISSION && results.length != 0 &&
            results[0] == android.content.pm.PackageManager.PERMISSION_GRANTED) resumeWifiDirect();
    }
    @Override protected void onPause() {
        if (hasWindowFocus()) releaseRemoteInput();
        foreground = false;
        incomingControls.stopRateTimer();
        outgoingControls.stopRateTimer();
        if (wifiDirect != null) wifiDirect.pause();
        if (gameBrowser != null) gameBrowser.dialog.dismiss();
        final Session controller = mediaSession;
        if (controller != null) root.postDelayed(() -> {
            if (!foreground && mediaSession == controller) closeMediaRemote("리모컨 연결을 닫았습니다.");
        }, 1000);
        DeviceService.hideFrom(this);
        super.onPause();
    }
    @Override protected void onSaveInstanceState(Bundle state) {
        state.putString("restorePeer", request == null ? restorePeer : request.key());
        state.putString("pendingFileKey", pendingFileKey);
        state.putString("shareHost", shareHost);
        state.putString("shareKey", shareKey);
        state.putBoolean("settingsOpen", settingsScreen.getVisibility() == View.VISIBLE);
        super.onSaveInstanceState(state);
    }
    @Override protected void onDestroy() {
        destroying = true;
        closeWifiDirect();
        getSystemService(InputManager.class).unregisterInputDeviceListener(controllerDevices);
        if (fileTransfer != null) fileTransfer.cancel();
        closeMediaRemote("");
        if (request != null && Build.VERSION.SDK_INT >= 33)
            getOnBackInvokedDispatcher().unregisterOnBackInvokedCallback(viewerBack);
        if (remoteMenu != null) remoteMenu.dismiss();
        request = null;
        stopTransport();
        destroyTouchInput(touchInput);
        touchInput = 0;
        super.onDestroy();
    }
}
