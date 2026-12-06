
package com.fw3.transfer.viewer;

import android.content.Context;
import android.content.SharedPreferences;
import android.security.keystore.KeyGenParameterSpec;
import android.security.keystore.KeyProperties;
import android.util.Base64;
import java.io.IOException;
import java.nio.charset.StandardCharsets;
import java.security.KeyStore;
import java.util.Arrays;
import javax.crypto.Cipher;
import javax.crypto.KeyGenerator;
import javax.crypto.SecretKey;
import javax.crypto.spec.GCMParameterSpec;

final class RelayPreferences {
    private static final String ALIAS = "FW3 Relay settings";
    private static final String PREFS = "fw3-relay";
    private static final String HOST = "host", PORT = "port", IV = "iv", SEALED = "key";
    private static final String RECEIVING = "receiving";

    private static SharedPreferences prefs(Context context) {
        return context.getSharedPreferences(PREFS, Context.MODE_PRIVATE);
    }

    static String host(Context context) { return prefs(context).getString(HOST, ""); }
    static int port(Context context) { return prefs(context).getInt(PORT, 47641); }
    static boolean stored(Context context) { return prefs(context).contains(SEALED); }
    static boolean receiving(Context context) { return prefs(context).getBoolean(RECEIVING, true); }

    static synchronized RelayRoute load(Context context) throws Exception {
        var preferences = prefs(context);
        String encoded = preferences.getString(SEALED, null);
        if (encoded == null) return null;
        String host = preferences.getString(HOST, "");
        int port = preferences.getInt(PORT, 0);
        var cipher = Cipher.getInstance("AES/GCM/NoPadding");
        byte[] iv = Base64.decode(preferences.getString(IV, ""), Base64.NO_WRAP);
        cipher.init(Cipher.DECRYPT_MODE, key(false), new GCMParameterSpec(128, iv));
        cipher.updateAAD(endpoint(host, port));
        byte[] clear = cipher.doFinal(Base64.decode(encoded, Base64.NO_WRAP));
        try { return RelayRoute.fromKey(host, port, clear); }
        finally { Arrays.fill(clear, (byte)0); }
    }

    static synchronized void save(Context context, RelayRoute route, boolean receive) throws Exception {
        var cipher = Cipher.getInstance("AES/GCM/NoPadding");
        cipher.init(Cipher.ENCRYPT_MODE, key(true));
        cipher.updateAAD(endpoint(route.host(), route.port()));
        byte[] clear = route.keyBytes();
        byte[] sealed;
        try { sealed = cipher.doFinal(clear); }
        finally { Arrays.fill(clear, (byte)0); }
        if (!prefs(context).edit().putString(HOST, route.host()).putInt(PORT, route.port())
                .putString(IV, Base64.encodeToString(cipher.getIV(), Base64.NO_WRAP))
                .putString(SEALED, Base64.encodeToString(sealed, Base64.NO_WRAP))
                .putBoolean(RECEIVING, receive).commit())
            throw new IOException("중계 서버 설정을 저장할 수 없습니다.");
    }

    static synchronized void clear(Context context) throws IOException {
        if (!prefs(context).edit().clear().commit()) throw new IOException("중계 서버 설정을 지울 수 없습니다.");
    }

    private static byte[] endpoint(String host, int port) {
        return (host + "\n" + port).getBytes(StandardCharsets.US_ASCII);
    }

    private static SecretKey key(boolean create) throws Exception {
        var store = KeyStore.getInstance("AndroidKeyStore");
        store.load(null);
        var existing = store.getKey(ALIAS, null);
        if (existing instanceof SecretKey saved) return saved;
        if (!create) throw new IOException("저장된 중계 키를 열 수 없습니다. 키를 다시 입력하세요.");
        var generator = KeyGenerator.getInstance(KeyProperties.KEY_ALGORITHM_AES, "AndroidKeyStore");
        generator.init(new KeyGenParameterSpec.Builder(ALIAS, KeyProperties.PURPOSE_ENCRYPT | KeyProperties.PURPOSE_DECRYPT)
            .setBlockModes(KeyProperties.BLOCK_MODE_GCM).setEncryptionPaddings(KeyProperties.ENCRYPTION_PADDING_NONE)
            .setKeySize(256).build());
        return generator.generateKey();
    }
}
