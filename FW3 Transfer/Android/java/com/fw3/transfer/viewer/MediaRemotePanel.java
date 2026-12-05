package com.fw3.transfer.viewer;

import android.content.Context;
import android.content.res.ColorStateList;
import android.content.res.Configuration;
import android.graphics.Typeface;
import android.graphics.drawable.GradientDrawable;
import android.graphics.drawable.RippleDrawable;
import android.media.AudioAttributes;
import android.media.AudioManager;
import android.media.SoundPool;
import android.os.SystemClock;
import android.text.TextUtils;
import android.view.Gravity;
import android.view.View;
import android.widget.Button;
import android.widget.ImageButton;
import android.widget.ImageView;
import android.widget.LinearLayout;
import android.widget.TextView;
import java.util.ArrayList;
import java.util.function.IntConsumer;

final class MediaRemotePanel extends LinearLayout {
    static final int BACKGROUND = 0xff0c161a;
    private static final int MINT = 0xffc5f7df;
    private static final int OUTLINE = 0xff2c494d;
    private static final int KEY = 0xff172b30;
    private static final int TEXT = 0xffeffaf6;
    private static final int LABEL = 0xffd2ece5;

    private final ArrayList<View> keys = new ArrayList<>();
    private final TextView status;
    private final View indicator;
    private final LinearLayout cards, playback, volume, transport;
    private final VolumeJog volumeJog;
    private final ImageButton previous, play, next;
    private final IntConsumer send;
    private boolean columns, expanded, largeKeys;
    private SoundPool sounds;
    private int clickSample;
    private boolean clickReady;
    private long lastClick;

    static boolean hasExpandedScreen(Context context) {
        return context.getResources().getConfiguration().smallestScreenWidthDp >= 600;
    }

    MediaRemotePanel(Context context, String pc, IntConsumer send, Runnable disconnect) {
        super(context);
        this.send = send;
        setOrientation(VERTICAL);
        setGravity(Gravity.CENTER_VERTICAL);
        setPadding(dp(18), dp(22), dp(18), dp(22));

        var header = row();
        var identity = column();
        var title = label("멀티미디어", 27, TEXT);
        title.setTypeface(null, Typeface.BOLD);
        title.setAccessibilityHeading(true);
        identity.addView(title);

        var connection = row();
        indicator = new View(context);
        indicator.setImportantForAccessibility(IMPORTANT_FOR_ACCESSIBILITY_NO);
        indicator.setBackground(shape(4, 0xff7e9894, 0));
        var dot = new LayoutParams(dp(7), dp(7));
        dot.rightMargin = dp(7);
        connection.addView(indicator, dot);
        status = label(pc + " · 연결 중…", 13, 0xffaecac3);
        status.setSingleLine(true);
        status.setEllipsize(TextUtils.TruncateAt.END);
        status.setAccessibilityLiveRegion(ACCESSIBILITY_LIVE_REGION_POLITE);
        connection.addView(status, new LayoutParams(0, -2, 1f));
        var statusLayout = new LayoutParams(-1, -2);
        statusLayout.topMargin = dp(7);
        identity.addView(connection, statusLayout);
        header.addView(identity, new LayoutParams(0, -2, 1f));

        var close = icon("연결 끊기", R.drawable.ic_remote_close, 48, 24, shape(16, KEY, OUTLINE));
        close.setOnClickListener(view -> disconnect.run());
        var closeLayout = new LayoutParams(dp(48), dp(48));
        closeLayout.leftMargin = dp(12);
        header.addView(close, closeLayout);
        addView(header, new LayoutParams(-1, -2));

        cards = column();
        var content = new LayoutParams(-1, -2);
        content.topMargin = dp(18);
        addView(cards, content);

        playback = card();
        var lighting = new GradientDrawable(GradientDrawable.Orientation.TOP_BOTTOM,
            new int[]{0xff1b4847, 0xff152e33, 0xff122126});
        lighting.setGradientType(GradientDrawable.RADIAL_GRADIENT);
        lighting.setGradientCenter(.5f, .55f);
        lighting.setGradientRadius(dp(170));
        lighting.setCornerRadius(dp(25));
        lighting.setStroke(dp(1), 0xff274448);
        playback.setBackground(lighting);

        var playbackHeader = row();
        playbackHeader.addView(heading("재생"), new LayoutParams(0, -2, 1f));
        var stop = pill("정지", R.drawable.ic_media_stop, 17);
        bind(stop, 3);
        playbackHeader.addView(stop, new LayoutParams(-2, dp(48)));
        playback.addView(playbackHeader, new LayoutParams(-1, -2));

        transport = row();
        transport.setGravity(Gravity.CENTER);
        transport.setPadding(0, dp(14), 0, dp(6));
        previous = icon("이전 트랙", R.drawable.ic_media_previous, 58, 24, shape(29, 0xff183238, OUTLINE));
        bind(previous, 0);
        transport.addView(previous, new LayoutParams(dp(58), dp(58)));

        var playFace = new GradientDrawable(GradientDrawable.Orientation.TL_BR,
            new int[]{0xffcef9e5, 0xff76dcc8});
        playFace.setCornerRadius(dp(50));
        playFace.setStroke(dp(1), MINT);
        play = icon("재생 또는 일시정지", R.drawable.ic_media_play_pause, 100, 39, playFace);
        play.setImageTintList(ColorStateList.valueOf(0xff143744));
        bind(play, 1);
        var playLayout = new LayoutParams(dp(100), dp(100));
        playLayout.leftMargin = playLayout.rightMargin = dp(12);
        transport.addView(play, playLayout);

        next = icon("다음 트랙", R.drawable.ic_media_next, 58, 24, shape(29, 0xff183238, OUTLINE));
        bind(next, 2);
        transport.addView(next, new LayoutParams(dp(58), dp(58)));
        playback.addView(transport, new LayoutParams(-1, -2));
        cards.addView(playback, new LayoutParams(-1, -2));

        volume = card();
        var volumeHeading = heading("PC 볼륨");
        volumeHeading.setGravity(Gravity.CENTER_VERTICAL);
        volume.addView(volumeHeading, new LayoutParams(-1, dp(48)));
        volumeJog = new VolumeJog(context, this::command);
        trackControl(volumeJog);
        volume.addView(volumeJog, jogLayout(false));
        var mute = pill("음소거", R.drawable.ic_media_mute, 18);
        bind(mute, 5);
        var muteLayout = new LayoutParams(dp(112), dp(48));
        muteLayout.topMargin = dp(12);
        muteLayout.gravity = Gravity.CENTER_HORIZONTAL;
        volume.addView(mute, muteLayout);
        var volumeLayout = new LayoutParams(-1, -2);
        volumeLayout.topMargin = dp(12);
        cards.addView(volume, volumeLayout);
    }

    void connected(String pc) {
        status.setText(pc + " · 연결됨");
        indicator.setBackground(shape(4, 0xff6bd6c3, 0));
        for (var key : keys) {
            key.setEnabled(true);
            key.setAlpha(1f);
        }
    }

    @Override protected void onSizeChanged(int width, int height, int previousWidth, int previousHeight) {
        super.onSizeChanged(width, height, previousWidth, previousHeight);
        final boolean full = hasExpandedScreen(getContext()) && width >= dp(600);
        final boolean large = full && width >= dp(660);
        boolean wide = full || (width >= dp(560) &&
            getResources().getConfiguration().orientation == Configuration.ORIENTATION_LANDSCAPE);
        if (wide == columns && full == expanded && large == largeKeys) return;
        columns = wide;
        expanded = full;
        largeKeys = large;
        post(() -> {
            setPadding(dp(expanded ? 28 : 18), dp(22), dp(expanded ? 28 : 18), dp(22));
            setGravity(expanded ? Gravity.TOP : Gravity.CENTER_VERTICAL);
            var cardLayout = expanded ? new LayoutParams(-1, 0, 1f) : new LayoutParams(-1, -2);
            cardLayout.topMargin = dp(18);
            cards.setLayoutParams(cardLayout);
            cards.setOrientation(columns ? HORIZONTAL : VERTICAL);
            int columnHeight = expanded ? -1 : -2;
            playback.setLayoutParams(columns ? new LayoutParams(0, columnHeight, 1.45f) : new LayoutParams(-1, -2));
            var volumeLayout = columns ? new LayoutParams(0, columnHeight, 1f) : new LayoutParams(-1, -2);
            if (columns) volumeLayout.leftMargin = dp(12);
            else volumeLayout.topMargin = dp(12);
            volume.setLayoutParams(volumeLayout);
            playback.setMinimumHeight(0);
            volume.setMinimumHeight(0);
            transport.setLayoutParams(expanded ? new LayoutParams(-1, 0, 1f) : new LayoutParams(-1, -2));
            transport.setPadding(0, dp(expanded ? 25 : 14), 0, dp(expanded ? 12 : 6));
            int trackSize = largeKeys ? 72 : expanded ? 66 : 58;
            int trackGlyph = expanded ? 30 : 24;
            resizeTransport(previous, trackSize, trackGlyph, 0);
            resizeTransport(play, largeKeys ? 128 : expanded ? 112 : 100, expanded ? 50 : 39,
                largeKeys ? 17 : expanded ? 13 : 12);
            resizeTransport(next, trackSize, trackGlyph, 0);
            volumeJog.setLayoutParams(jogLayout(expanded));
        });
    }

    private void resizeTransport(ImageButton button, int size, int glyph, int gap) {
        var layout = new LayoutParams(dp(size), dp(size));
        layout.leftMargin = layout.rightMargin = dp(gap);
        button.setLayoutParams(layout);
        int inset = dp((size - glyph) / 2);
        button.setPadding(0, inset, 0, inset);
        // Keep the transport keys circular at both sizes.
        var ripple = (RippleDrawable)button.getBackground();
        ((GradientDrawable)ripple.getDrawable(0)).setCornerRadius(dp(size) / 2f);
    }

    private void bind(View key, int command) {
        key.setOnClickListener(view -> command(command));
        trackControl(key);
    }

    @Override protected void onAttachedToWindow() {
        super.onAttachedToWindow();
        sounds = new SoundPool.Builder().setMaxStreams(1)
            .setAudioAttributes(new AudioAttributes.Builder().setUsage(AudioAttributes.USAGE_ASSISTANCE_SONIFICATION)
                .setContentType(AudioAttributes.CONTENT_TYPE_SONIFICATION).build()).build();
        sounds.setOnLoadCompleteListener((pool, sample, status) -> {
            if (pool == sounds && sample == clickSample) clickReady = status == 0;
        });
        clickSample = sounds.load(getContext(), R.raw.media_click, 1);
    }

    @Override protected void onDetachedFromWindow() {
        if (sounds != null) sounds.release();
        sounds = null;
        clickReady = false;
        super.onDetachedFromWindow();
    }

    private void command(int key) {
        send.accept(key);
        long now = SystemClock.uptimeMillis();
        if (!clickReady || sounds == null || now - lastClick < 65) return;
        var audio = getContext().getSystemService(AudioManager.class);
        if (audio == null || audio.getRingerMode() != AudioManager.RINGER_MODE_NORMAL) return;
        lastClick = now;
        sounds.play(clickSample, .48f, .48f, 1, 0, 1f);
    }

    private void trackControl(View key) {
        key.setSoundEffectsEnabled(false);
        key.setEnabled(false);
        key.setAlpha(.45f);
        keys.add(key);
    }

    private LayoutParams jogLayout(boolean fill) {
        var params = fill ? new LayoutParams(-1, 0, 1f) : new LayoutParams(-1, dp(columns ? 144 : 170));
        params.topMargin = dp(6);
        return params;
    }

    private LinearLayout card() {
        var card = column();
        card.setPadding(dp(16), dp(14), dp(16), dp(17));
        card.setBackground(shape(25, 0xff122126, 0xff274448));
        return card;
    }

    private LinearLayout row() {
        var row = new LinearLayout(getContext());
        row.setGravity(Gravity.CENTER_VERTICAL);
        return row;
    }

    private LinearLayout column() {
        var column = new LinearLayout(getContext());
        column.setOrientation(VERTICAL);
        return column;
    }

    private TextView heading(String value) {
        var heading = label(value, 15, LABEL);
        heading.setTypeface(null, Typeface.BOLD);
        heading.setAccessibilityHeading(true);
        return heading;
    }

    private TextView label(String value, int size, int color) {
        var label = new TextView(getContext());
        label.setText(value);
        label.setTextColor(color);
        label.setTextSize(size);
        return label;
    }

    private GradientDrawable shape(int radius, int color, int stroke) {
        var surface = new GradientDrawable();
        surface.setCornerRadius(dp(radius));
        surface.setColor(color);
        if (stroke != 0) surface.setStroke(dp(1), stroke);
        return surface;
    }

    private RippleDrawable ripple(GradientDrawable surface) {
        return new RippleDrawable(ColorStateList.valueOf(0x476bd6c3), surface, null);
    }

    private ImageButton icon(String label, int graphic, int height, int glyph, GradientDrawable surface) {
        var key = new ImageButton(getContext());
        key.setContentDescription(label);
        key.setTooltipText(label);
        key.setImageResource(graphic);
        key.setScaleType(ImageView.ScaleType.FIT_CENTER);
        int inset = dp((height - glyph) / 2);
        key.setPadding(0, inset, 0, inset);
        key.setBackground(ripple(surface));
        return key;
    }

    private Button pill(String label, int graphic, int glyph) {
        var key = new Button(getContext());
        key.setText(label);
        key.setAllCaps(false);
        key.setTextSize(12);
        key.setTextColor(LABEL);
        key.setMinWidth(0);
        key.setMinimumWidth(0);
        key.setMinHeight(0);
        key.setMinimumHeight(0);
        key.setLetterSpacing(0);
        key.setGravity(Gravity.CENTER);
        key.setPadding(dp(10), 0, dp(10), 0);
        key.setCompoundDrawablePadding(dp(6));
        var drawable = getContext().getDrawable(graphic);
        drawable.setBounds(0, 0, dp(glyph), dp(glyph));
        key.setCompoundDrawablesRelative(drawable, null, null, null);
        key.setBackground(ripple(shape(14, KEY, OUTLINE)));
        return key;
    }

    private int dp(int value) {
        return Math.round(value * getResources().getDisplayMetrics().density);
    }
}
