package com.fw3.transfer.viewer;

import android.app.Activity;
import android.app.AlertDialog;
import android.content.BroadcastReceiver;
import android.content.ClipData;
import android.content.ClipboardManager;
import android.content.Context;
import android.content.Intent;
import android.content.IntentFilter;
import android.graphics.Color;
import android.media.projection.MediaProjectionConfig;
import android.media.projection.MediaProjectionManager;
import android.net.Uri;
import android.os.Build;
import android.os.Bundle;
import android.os.SystemClock;
import android.provider.DocumentsContract;
import android.text.InputType;
import android.text.TextUtils;
import android.text.format.Formatter;
import android.view.Gravity;
import android.view.MotionEvent;
import android.view.Surface;
import android.view.SurfaceHolder;
import android.view.SurfaceView;
import android.view.View;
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
import java.util.concurrent.ArrayBlockingQueue;
import java.util.concurrent.RejectedExecutionException;
import java.util.concurrent.ScheduledThreadPoolExecutor;
import java.util.concurrent.ThreadPoolExecutor;
import java.util.concurrent.TimeUnit;
import java.util.function.IntSupplier;

public final class ViewerActivity extends Activity implements SurfaceHolder.Callback {
    static { System.loadLibrary("fw3viewer"); }
    private native String runViewer(Transport transport, Surface surface, String key, int rate,
                                    int width, int height, int displayScale, boolean singleDisplay);
    private native String runController(Transport transport, String key);
    private static native byte[] makeInputPacket(int action, int x, int y, int videoWidth, int videoHeight,
                                                 int targetWidth, int targetHeight);

    private FrameLayout root, videoArea;
    private LinearLayout form, toolbar, peerSettings, deviceRows;
    private ScrollView homeScreen, settingsScreen;
    private EditText addressInput, hostKeyInput, deviceNameInput;
    private TextView hint, settingsHint, folderSummary, relayHint;
    private android.window.OnBackInvokedCallback settingsBack;
    private SurfaceView video;
    private Spinner rateInput;
    private static final int[] RATES = {32, 48, 64, 72, 80};
    private static final int[] RELAY_RETRY_MS = {750, 1500, 3000, 6000, 8000, 10000};
    private static final byte MEDIA_KEY = 18;
    private FileTransfer fileTransfer;
    private static final int PICK_FILE = 21, SHARE_SCREEN = 22, PICK_FOLDER = 23, PICK_SEND_FOLDER = 24;
    private static final int OPEN_DEVICE_FILE = 25, SAVE_DEVICE_FILE = 26, OPEN_RELAY_FILE = 27;
    private static final int NOTIFICATION_PERMISSION = 28;
    private static final String NOTIFICATION_PERMISSION_ANSWERED = "fileNotificationPermissionAnswered";
    private boolean askingNotificationPermission;
    private Button shareScreen;
    private TransferControls outgoingControls, incomingControls;
    private String shareHost, shareKey, pendingFileKey;
    private RelayRoute shareRoute;
    private boolean importedPairing;
    private List<PeerDirectory.Device> displayedDevices = List.of();
    private List<String> displayedStates = List.of();
    private final BroadcastReceiver shareState = new BroadcastReceiver() {
        @Override public void onReceive(Context context, Intent intent) {
            if (RemoteHost.STATE_CHANGED.equals(intent.getAction())) updateShareButton();
            else if (DeviceService.TRANSFER_UPDATE.equals(intent.getAction())) updateIncomingControls();
            else updateDeviceState();
        }
    };
    private volatile KeyStore.PrivateKeyEntry identity;
    private volatile boolean destroying;
    private int remoteWidth = 1920, remoteHeight = 1080;
    private TextView remoteDisplayInfo;
    private MobileDisplay activeMobileDisplay;
    private Transport active;
    private Session sender;
    private Request request;
    private MediaRemotePanel mediaPanel;
    private ScrollView mediaScreen;
    private Session mediaSession;
    private String mediaHost;
    private boolean mediaReady;
    private android.window.OnBackInvokedCallback mediaBack;
    private String restorePeer;
    private boolean foreground, resumable;
    private int retries;
    private long retryAfter;
    private boolean streaming, pointerDown;
    private int pointer = -1, x, y;
    private long lastMove;
    private final ThreadLocal<Transport> workerSession = new ThreadLocal<>();

    private record Request(InetAddress address, int port, String key, int rate, RelayRoute relay,
                           int displayScale, boolean lighter, boolean singleDisplay) {}
    private record MobileDisplay(int width, int height, int scale) {}

    private final class Session implements AutoCloseable {
        final Transport transport;
        final ThreadPoolExecutor writes = new ThreadPoolExecutor(1, 1, 0, TimeUnit.MILLISECONDS,
            new ArrayBlockingQueue<>(128));
        final ScheduledThreadPoolExecutor keepAlive = new ScheduledThreadPoolExecutor(1);
        Session(Transport transport) { this.transport = transport; }
        void send(byte[] packet) {
            try {
                writes.execute(() -> {
                    try { transport.write(packet, packet.length); }
                    catch (Exception failure) { transport.close(); }
                });
            } catch (RejectedExecutionException full) { transport.close(); }
        }
        void start() {
            keepAlive.scheduleWithFixedDelay(() -> send(makeInputPacket(5, 0, 0, 0, 0, 0, 0)), 2, 2, TimeUnit.SECONDS);
        }
        public void close() { keepAlive.shutdownNow(); writes.shutdownNow(); transport.close(); }
    }

    @Override public void onCreate(Bundle state) {
        super.onCreate(state);
        var preferences = getPreferences(MODE_PRIVATE);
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
        video.getHolder().addCallback(this);
        video.setOnTouchListener((target, event) -> touch(event));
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
        peerSettings.addView(actionButton("원격 터치 설정", R.drawable.ic_remote_touch, () -> startActivity(
            new Intent(android.provider.Settings.ACTION_ACCESSIBILITY_SETTINGS))));
        section(peerSettings, "받은 파일");
        var automaticFiles = new android.widget.Switch(this);
        automaticFiles.setText("승인한 모든 기기의 파일 자동 승인");
        automaticFiles.setChecked(DeviceService.automaticFiles(this));
        automaticFiles.setOnCheckedChangeListener((view, enabled) -> DeviceService.setAutomaticFiles(this, enabled));
        peerSettings.addView(automaticFiles, new LinearLayout.LayoutParams(-1, -2));
        folderSummary = text(DownloadFolder.DEFAULT_LABEL, 14);
        peerSettings.addView(folderSummary);
        LinearLayout folders = new LinearLayout(this);
        addAction(folders, button("다운로드 위치 변경", this::chooseDownloadFolder), R.drawable.ic_folder);
        addAction(folders, button("기본 폴더 사용", () -> {
            DownloadFolder.set(this, null);
            updateFolderSummary();
        }), R.drawable.ic_receive_file);
        peerSettings.addView(folders);
        settingsHint = text("", 14);
        settingsHint.setAccessibilityLiveRegion(View.ACCESSIBILITY_LIVE_REGION_POLITE);
        peerSettings.addView(settingsHint);
        peerSettings.addView(actionButton("FW3 Transfer 종료", R.drawable.ic_exit, this::exitApp));

        toolbar = new LinearLayout(this);
        toolbar.setGravity(Gravity.CENTER_VERTICAL);
        toolbar.setBackgroundColor(0xdd143744);
        remoteDisplayInfo = text("", 12);
        remoteDisplayInfo.setPadding(dp(8), 0, 0, 0);
        remoteDisplayInfo.setVisibility(View.GONE);
        toolbar.addView(remoteDisplayInfo);
        toolbar.addView(button("연결 끊기", () -> finishSession("연결을 닫았습니다.")));
        root.addView(toolbar, new FrameLayout.LayoutParams(-2, -2, Gravity.TOP | Gravity.END));
        toolbar.setVisibility(View.GONE);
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
        if (mediaSession != null) closeMediaRemote("리모컨 연결을 닫았습니다.");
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
        updateIncomingControls();
        if (service == null) {
            renderDevices(null);
            return;
        }
        identity = service.identity;
        var peers = service.peers;
        if (peers != null && !importedPairing) {
            importedPairing = true;
            var previous = getPreferences(MODE_PRIVATE);
            if (!previous.getBoolean("legacyPeerImported", false)) {
                String key = previous.getString("hostKey", "");
                String host = previous.getString("host", "");
                try {
                    if (PeerDirectory.keyValid(key) && !peers.paired(key))
                        peers.remember(new PeerDirectory.Device(key, "등록한 PC", host, 0));
                } catch (Exception ignored) {}
                previous.edit().putBoolean("legacyPeerImported", true).apply();
            }
        }
        renderDevices(peers);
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

    private void refreshDevices() {
        var peers = directory();
        if (peers != null) {
            peers.refresh();
            hint.setText("주변 기기를 다시 검색합니다.");
        }
    }

    private void renderDevices(PeerDirectory peers) {
        List<PeerDirectory.Device> devices = peers == null ? List.of() : peers.devices();
        List<String> states = new ArrayList<>();
        for (var peer : devices) {
            Boolean external = peers.relayOnline(peer.key());
            String presence = peer.online() ? "온라인" : !peers.relayPeer(peer.key()) ? "오프라인" :
                external == null ? "외부망" : external ? "외부망 온라인" : "외부망 오프라인";
            String approval = peers.automatic(peer.key()) ? "자동 수신" : peers.paired(peer.key()) ? "승인됨" : "승인 전";
            states.add(presence + " · " + approval);
        }
        if (deviceRows.getChildCount() != 0 && devices.equals(displayedDevices) && states.equals(displayedStates)) return;
        displayedDevices = devices;
        displayedStates = states;
        deviceRows.removeAllViews();
        if (devices.isEmpty()) {
            var empty = text("주변에 연결할 기기가 없습니다.", 14);
            empty.setPadding(dp(8), dp(10), dp(8), dp(10));
            deviceRows.addView(empty);
        }
        for (int index = 0; index < devices.size(); index++) {
            var peer = devices.get(index);
            var state = states.get(index);
            var row = new LinearLayout(this);
            row.setGravity(Gravity.CENTER_VERTICAL);
            row.setMinimumHeight(dp(64));
            row.setPadding(dp(12), dp(8), dp(12), dp(8));
            var surface = new android.graphics.drawable.GradientDrawable();
            surface.setCornerRadius(dp(8));
            surface.setColor(0xff20333b);
            row.setBackground(new android.graphics.drawable.RippleDrawable(
                android.content.res.ColorStateList.valueOf(0x446bd6c3), surface, null));
            var layout = new LinearLayout.LayoutParams(-1, -2);
            layout.topMargin = dp(6);
            deviceRows.addView(row, layout);
            var device = new ImageView(this);
            device.setImageResource(peer.android() ? R.drawable.ic_share_screen : R.drawable.ic_pc_screen);
            boolean online = peer.online() || Boolean.TRUE.equals(peers.relayOnline(peer.key()));
            device.setAlpha(online ? 1f : .50f);
            row.addView(device, new LinearLayout.LayoutParams(dp(26), dp(26)));
            var labels = new LinearLayout(this);
            labels.setOrientation(LinearLayout.VERTICAL);
            var labelLayout = new LinearLayout.LayoutParams(0, -2, 1);
            labelLayout.setMarginStart(dp(12));
            row.addView(labels, labelLayout);
            var name = text(peer.name(), 17);
            name.setSingleLine(true);
            name.setEllipsize(android.text.TextUtils.TruncateAt.END);
            labels.addView(name);
            var description = text(state, 12);
            description.setTextColor(online ? 0xffa9f1df : 0xffb3c3c8);
            labels.addView(description);
            var arrow = new ImageView(this);
            arrow.setImageResource(R.drawable.ic_more);
            row.addView(arrow, new LinearLayout.LayoutParams(dp(20), dp(20)));
            row.setContentDescription(peer.name() + ", " + state);
            row.setFocusable(true);
            row.setOnClickListener(anchor -> showDeviceMenu(anchor, peer));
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
        if (uri == null) return;
        new Thread(() -> {
            try {
                int permission = result.getFlags() & (Intent.FLAG_GRANT_READ_URI_PERMISSION | Intent.FLAG_GRANT_WRITE_URI_PERMISSION);
                getContentResolver().takePersistableUriPermission(uri, permission);
                DownloadFolder.validate(this, uri);
                DownloadFolder.set(this, uri);
                runOnUiThread(this::updateFolderSummary);
            } catch (Exception failure) { runOnUiThread(() -> error("다운로드 위치", failure)); }
        }, "FW3 download preference").start();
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
                try {
                    RelayRoute route = savedRelay(peer);
                    startFileJob(transferAddress(peer, route), peer.key(), peer.name(), route).startFolder(source);
                } catch (Exception problem) { error("폴더 전송", problem); }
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
        try {
            RelayRoute route = savedRelay(peer);
            var direct = transferAddress(peer, route);
            requestScreenShare(direct == null ? null : peer.address(), peer.key(), route);
        } catch (Exception problem) { error("폰 화면 공유", problem); }
    }

    private void requestScreenShare(String host, String key, RelayRoute route) {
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
        try {
            RelayRoute route = savedRelay(peer);
            startFileJob(transferAddress(peer, route), peer.key(), peer.name(), route).start(files);
        } catch (Exception problem) { error("파일 전송", problem); }
    }

    private FileTransfer startFileJob(InetAddress address, String key, String name, RelayRoute route)
            throws java.io.IOException {
        if (identity == null || fileTransfer != null) throw new java.io.IOException("다른 전송을 먼저 마치세요.");
        fileTransfer = new FileTransfer(getApplicationContext(), identity, address, key,
            message -> runOnUiThread(() -> hint.setText(message)),
            message -> runOnUiThread(() -> {
                fileTransfer = null;
                outgoingControls.update(null);
                if (!destroying) hint.setText(message);
            }), route);
        fileTransfer.observeTransfer(() -> runOnUiThread(() -> outgoingControls.update(fileTransfer)));
        outgoingControls.update(fileTransfer);
        homeScreen.scrollTo(0, 0);
        hint.setText(name + "에 보낼 파일을 준비하고 있습니다…");
        return fileTransfer;
    }

    private final class TransferControls {
        private final LinearLayout panel;
        private final Button pause, resume, stop;
        private final TextView name, amount, speed;
        private final boolean outgoing;
        private FileTransfer job;
        private final Runnable expireRate = this::updateSpeed;

        TransferControls(LinearLayout form, String title, boolean outgoing) {
            this.outgoing = outgoing;
            panel = new LinearLayout(ViewerActivity.this);
            panel.setOrientation(LinearLayout.VERTICAL);
            panel.addView(text(title, 14));
            name = text("", 14);
            name.setSingleLine();
            name.setEllipsize(TextUtils.TruncateAt.MIDDLE);
            amount = text("", 13);
            speed = text("", 13);
            for (var line : List.of(name, amount, speed)) {
                line.setVisibility(View.GONE);
                panel.addView(line);
            }
            var buttons = new LinearLayout(ViewerActivity.this);
            pause = button("일시 정지", () -> request('P'));
            resume = button("재개", () -> request('R'));
            stop = button("정지", () -> request('S'));
            for (var action : List.of(pause, resume, stop))
                buttons.addView(action, new LinearLayout.LayoutParams(0, -2, 1));
            panel.addView(buttons);
            panel.setVisibility(View.GONE);
            form.addView(panel);
        }

        void update(FileTransfer transfer) {
            job = transfer;
            var state = job == null ? FileTransfer.ControlState.unavailable : job.controlState();
            panel.setVisibility(job != null && (outgoing || state != FileTransfer.ControlState.unavailable) ?
                View.VISIBLE : View.GONE);
            pause.setEnabled(state == FileTransfer.ControlState.running);
            resume.setEnabled(state == FileTransfer.ControlState.paused);
            stop.setEnabled(state != FileTransfer.ControlState.pending);
            var progress = job == null ? null : job.progress();
            int visibility = progress == null ? View.GONE : View.VISIBLE;
            name.setVisibility(visibility);
            amount.setVisibility(visibility);
            speed.setVisibility(visibility);
            if (progress != null) {
                name.setText(progress.file());
                amount.setText(progress.route() + " · " + formatBytes(progress.done()) + " / " +
                    formatBytes(progress.total()));
            }
            updateSpeed();
        }

        private String formatBytes(long bytes) {
            return Formatter.formatShortFileSize(ViewerActivity.this, bytes);
        }

        private void updateSpeed() {
            panel.removeCallbacks(expireRate);
            var progress = job == null ? null : job.progress();
            if (progress == null) return;
            long remaining = 1_000 - (SystemClock.elapsedRealtime() - progress.updatedAt());
            long current = remaining > 0 && !job.isPaused() ? progress.currentRate() : 0;
            speed.setText("현재 " + formatBytes(current) + "/s · 평균 " + formatBytes(progress.averageRate()) + "/s");
            if (current > 0) panel.postDelayed(expireRate, remaining);
        }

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
        if (target.displayScale() == 0) return new MobileDisplay(1920, 1080, 0);
        var config = getResources().getConfiguration();
        boolean unfolded = config.smallestScreenWidthDp >= 600;
        int shortSide = unfolded ? (target.lighter() ? 1386 : 1848) : (target.lighter() ? 936 : 1248);
        int longSide = unfolded ? (target.lighter() ? 1836 : 2448) : (target.lighter() ? 1478 : 1972);
        boolean landscape = config.orientation == android.content.res.Configuration.ORIENTATION_LANDSCAPE;
        return new MobileDisplay(landscape ? longSide : shortSide, landscape ? shortSide : longSide, target.displayScale());
    }

    private void startSession(PeerDirectory.Device peer) { startSession(peer, 0, false, false); }

    private void startSession(PeerDirectory.Device peer, int displayScale, boolean lighter, boolean singleDisplay) {
        if (identity == null || request != null || mediaSession != null) return;
        final InetAddress pc;
        final RelayRoute route = savedRelay(peer);
        try { pc = transferAddress(peer, route); }
        catch (Exception problem) { error("접속", problem); return; }
        int port = getIntent().getIntExtra("port", 47640);
        if (port < 1 || port > 65535) port = 47640;
        int choice = rateInput.getSelectedItemPosition();
        resumable = false;
        retries = 0;
        retryAfter = 0;
        var preferences = getPreferences(MODE_PRIVATE).edit().remove("resumeSession").putInt("rate", choice);
        if (pc != null) preferences.putString("host", peer.address()).putString("hostKey", peer.key());
        preferences.apply();
        showSession(new Request(pc, port, peer.key(), RATES[choice], route, displayScale, lighter, singleDisplay),
            peer.name() + "에 연결하고 있습니다…");
    }

    private void showSession(Request target, String message) {
        request = target;
        hint.setText(message);
        getWindow().addFlags(WindowManager.LayoutParams.FLAG_KEEP_SCREEN_ON);
        videoArea.setVisibility(View.VISIBLE);
        remoteDisplayInfo.setVisibility(View.GONE);
        toolbar.setVisibility(View.VISIBLE);
        fitVideo();
        startOnSurface();
    }

    private void startMediaRemote(PeerDirectory.Device peer) {
        if (identity == null || request != null || mediaSession != null || !foreground || destroying) return;
        final InetAddress address;
        try { address = Transport.lanAddress(peer.address()); }
        catch (Exception failure) { error("리모컨 연결", failure); return; }
        var transport = new Transport(identity);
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
                try { announceTo(address); } catch (Exception ignored) {}
                transport.open(address, 47640, null, peer.key());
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
        if (target == null || active != null || !foreground || destroying ||
                SystemClock.uptimeMillis() < retryAfter) return;
        Surface surface = video.getHolder().getSurface();
        if (!surface.isValid()) return;
        final var display = mobileDisplay(target);
        activeMobileDisplay = display;
        var transport = new Transport(identity);
        active = transport;
        sender = new Session(transport);
        new Thread(() -> {
            try {
                if (target.address() == null) transport.openRelay(target.relay(), target.key());
                else {
                    try { announceTo(target.address()); } catch (Exception ignored) {}
                    transport.open(target.address(), target.port(), target.relay(), target.key());
                }
                workerSession.set(transport);
                String result = runViewer(transport, surface, target.key(), target.rate(), display.width(),
                    display.height(), display.scale(), target.singleDisplay());
                runOnUiThread(() -> sessionEnded(transport, result));
            } catch (Exception problem) {
                runOnUiThread(() -> sessionEnded(transport, problem.getMessage()));
            } finally { workerSession.remove(); transport.close(); }
        }, "FW3 video").start();
    }

    // Native code calls these on its reader thread. UI updates also confirm the same session is active.
    private void streamOpened(int width, int height, int appliedScale) {
        Transport session = workerSession.get();
        runOnUiThread(() -> {
            if (active != session) return;
            remoteWidth = width; remoteHeight = height;
            if (appliedScale != 0) {
                remoteDisplayInfo.setText(width + "×" + height + " · " + appliedScale + "%");
                remoteDisplayInfo.setVisibility(View.VISIBLE);
            }
            hint.setText(session.connectionPath() + " · 화면 연결됨");
            fitVideo(); sender.start();
        });
    }
    private void firstFrame() {
        Transport session = workerSession.get();
        runOnUiThread(() -> {
            if (active != session) return;
            streaming = true;
            resumable = true;
            getPreferences(MODE_PRIVATE).edit().putBoolean("resumeSession",
                request != null && request.displayScale() == 0 && session.connectionPath().equals("LAN")).apply();
            root.postDelayed(() -> { if (active == session && streaming) retries = 0; }, 10000);
            ((View)form.getParent()).setVisibility(View.GONE);
        });
    }
    private void sessionEnded(Transport transport, String message) {
        if (active != transport) return;
        Request target = request;
        boolean canRelay = target.relay() != null;
        if (!resumable || retries >= (canRelay ? RELAY_RETRY_MS.length : 3)) {
            finishSession(!resumable && target.displayScale() != 0 ?
                (message == null ? "" : message + " · ") + "PC의 FW3 버전과 가상 모니터 설치를 확인하세요." : message);
            return;
        }
        int delay = canRelay ? RELAY_RETRY_MS[retries] : 350 << retries;
        retries++;
        retryAfter = SystemClock.uptimeMillis() + delay;
        stopTransport();
        showReconnect();
        root.postDelayed(() -> { if (request == target) startOnSurface(); }, delay);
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
        }
    }
    private boolean touch(MotionEvent motion) {
        if (!streaming || sender == null) return false;
        int action = motion.getActionMasked();
        if (action == MotionEvent.ACTION_CANCEL) {
            sender.send(inputPacket(4, 0, 0, 0, 0)); pointer = -1; pointerDown = false; return true;
        }
        if (action == MotionEvent.ACTION_DOWN) pointer = motion.getPointerId(0);
        int finger = motion.findPointerIndex(pointer);
        if (finger < 0) return true;
        x = Math.max(0, Math.min(65535, Math.round(motion.getX(finger) * 65535 / Math.max(1, video.getWidth() - 1))));
        y = Math.max(0, Math.min(65535, Math.round(motion.getY(finger) * 65535 / Math.max(1, video.getHeight() - 1))));
        if (action == MotionEvent.ACTION_DOWN) {
            pointerDown = true;
            sender.send(inputPacket(0, x, y, remoteWidth, remoteHeight));
        }
        if (action == MotionEvent.ACTION_MOVE && pointerDown) {
            long now = SystemClock.uptimeMillis();
            if (now - lastMove >= 12) {
                sender.send(inputPacket(1, x, y, remoteWidth, remoteHeight));
                lastMove = now;
            }
        }
        if (action == MotionEvent.ACTION_UP || (action == MotionEvent.ACTION_POINTER_UP && motion.getActionIndex() == finger)) {
            sender.send(inputPacket(2, x, y, remoteWidth, remoteHeight)); pointer = -1; pointerDown = false;
        }
        return true;
    }

    private byte[] inputPacket(int action, int x, int y, int width, int height) {
        var display = activeMobileDisplay;
        return makeInputPacket(action, x, y, width, height,
            display == null ? 1920 : display.width(), display == null ? 1080 : display.height());
    }

    @Override public void onConfigurationChanged(android.content.res.Configuration config) {
        super.onConfigurationChanged(config);
        var target = request;
        if (target == null || target.displayScale() == 0) return;
        root.postDelayed(() -> {
            if (request != target || !foreground || mobileDisplay(target).equals(activeMobileDisplay)) return;
            retries = 0;
            retryAfter = SystemClock.uptimeMillis() + 350;
            stopTransport();
            showReconnect();
            root.postDelayed(() -> { if (request == target) startOnSurface(); }, 350);
        }, 220);
    }
    private void stopTransport() {
        streaming = false;
        pointerDown = false;
        pointer = -1;
        active = null;
        if (sender != null) { sender.close(); sender = null; }
    }
    private void finishSession(String message) {
        request = null;
        retryAfter = 0;
        getPreferences(MODE_PRIVATE).edit().remove("resumeSession").apply();
        stopTransport();
        videoArea.setVisibility(View.INVISIBLE);
        toolbar.setVisibility(View.GONE);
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
        changes.addAction(DeviceService.TRANSFER_UPDATE);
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
        unregisterReceiver(shareState);
        super.onStop();
    }
    @Override protected void onResume() {
        super.onResume();
        foreground = true;
        DeviceService.showIn(this);
        startOnSurface();
        if (Build.VERSION.SDK_INT >= 33 && !askingNotificationPermission &&
            !getPreferences(MODE_PRIVATE).getBoolean(NOTIFICATION_PERMISSION_ANSWERED, false) &&
            checkSelfPermission(android.Manifest.permission.POST_NOTIFICATIONS) != android.content.pm.PackageManager.PERMISSION_GRANTED) {
            askingNotificationPermission = true;
            requestPermissions(new String[]{android.Manifest.permission.POST_NOTIFICATIONS}, NOTIFICATION_PERMISSION);
        }
    }
    @Override public void onRequestPermissionsResult(int request, String[] permissions, int[] results) {
        super.onRequestPermissionsResult(request, permissions, results);
        if (request == NOTIFICATION_PERMISSION && results.length != 0) {
            getPreferences(MODE_PRIVATE).edit().putBoolean(NOTIFICATION_PERMISSION_ANSWERED, true).apply();
        }
    }
    @Override protected void onPause() {
        foreground = false;
        final Session controller = mediaSession;
        if (controller != null) root.postDelayed(() -> {
            if (!foreground && mediaSession == controller) closeMediaRemote("리모컨 연결을 닫았습니다.");
        }, 1000);
        DeviceService.hideFrom(this);
        if (request != null) {
            stopTransport();
            showReconnect();
        }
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
        if (fileTransfer != null) fileTransfer.cancel();
        destroying = true;
        closeMediaRemote("");
        request = null;
        stopTransport();
        super.onDestroy();
    }
}
