package com.fw3.transfer.viewer;

import android.content.ContentResolver;
import android.content.Context;
import android.content.Intent;
import android.content.UriPermission;
import android.database.Cursor;
import android.net.Uri;
import android.os.Environment;
import android.provider.DocumentsContract;
import android.provider.MediaStore;
import android.provider.OpenableColumns;
import android.webkit.MimeTypeMap;
import java.io.IOException;
import java.util.HashMap;
import java.util.List;
import java.util.Locale;
import java.util.Objects;
import java.util.concurrent.LinkedBlockingQueue;
import java.util.concurrent.ThreadPoolExecutor;
import java.util.concurrent.TimeUnit;
import java.util.function.Consumer;

final class DownloadFolder {
    private static final String KEY = "downloadTree";
    static final String DEFAULT_LABEL = "다운로드 / FW3 Transfer";
    static final String DEFAULT_PATH = Environment.DIRECTORY_DOWNLOADS + "/FW3 Transfer/";
    private static final Object GRANTS = new Object();
    private static final HashMap<Uri, Integer> inUse = new HashMap<>();
    private static final int READ = Intent.FLAG_GRANT_READ_URI_PERMISSION;
    private static final int WRITE = Intent.FLAG_GRANT_WRITE_URI_PERMISSION;
    private static final ThreadPoolExecutor changes = new ThreadPoolExecutor(0, 1, 30, TimeUnit.SECONDS,
        new LinkedBlockingQueue<>(), task -> new Thread(task, "FW3 download preference"));

    static ReceiveNames names(ContentResolver resolver, Uri folder) throws IOException {
        var index = new ReceiveNames();
        var children = folder == null ? MediaStore.Downloads.EXTERNAL_CONTENT_URI :
            DocumentsContract.buildChildDocumentsUriUsingTree(folder, DocumentsContract.getTreeDocumentId(folder));
        String selection = folder == null ? MediaStore.Downloads.RELATIVE_PATH + " = ?" : null;
        String[] arguments = folder == null ? new String[]{DEFAULT_PATH} : null;
        var columns = folder == null ? new String[]{OpenableColumns.DISPLAY_NAME} :
            new String[]{OpenableColumns.DISPLAY_NAME, DocumentsContract.Document.COLUMN_DOCUMENT_ID};
        try (var result = resolver.query(children, columns, selection, arguments, null)) {
            if (folder != null && (result == null || result.getExtras().getBoolean(DocumentsContract.EXTRA_LOADING)))
                throw new IOException("저장 위치의 기존 항목을 확인할 수 없습니다.");
            if (result != null) while (result.moveToNext()) {
                var name = displayName(result, null);
                if (name != null) index.remember(name);
                if (folder != null) {
                    if (name == null || result.isNull(1) || result.getString(1).isEmpty())
                        throw new IOException("저장 위치에 확인할 수 없는 항목이 있습니다.");
                    index.addDocument(result.getString(1));
                }
            }
        } catch (RuntimeException unavailable) {
            if (folder != null) throw new IOException("저장 위치의 목록을 읽지 못했습니다.", unavailable);
            android.util.Log.w("FW3File", "Existing receive names are unavailable", unavailable);
        }
        return index;
    }

    static String savedName(ContentResolver resolver, Uri item, String requested) {
        try (var result = resolver.query(item, new String[]{OpenableColumns.DISPLAY_NAME}, null, null, null)) {
            if (result != null && result.moveToFirst()) return displayName(result, requested);
        } catch (RuntimeException unavailable) {
            android.util.Log.w("FW3File", "Saved item name is unavailable", unavailable);
        }
        return requested;
    }

    private static String displayName(Cursor result, String requested) {
        try {
            var actual = result.isNull(0) ? null : result.getString(0);
            return actual == null || actual.trim().isEmpty() ? requested : actual;
        } catch (RuntimeException unavailable) {
            android.util.Log.w("FW3File", "Saved item name is unavailable", unavailable);
            return requested;
        }
    }

    static String createdDocumentId(Uri parent, Uri child) throws IOException {
        var id = DocumentsContract.getDocumentId(child);
        if (!Objects.equals(parent.getAuthority(), child.getAuthority()) ||
                id.equals(DocumentsContract.getDocumentId(parent)))
            throw new IOException("저장 위치에서 새 항목을 확인하지 못했습니다.");
        return id;
    }

    static void verifyFileSize(long actualSize, long expectedSize) throws IOException {
        if (actualSize >= 0 && actualSize != expectedSize)
            throw new IOException("저장한 파일의 크기가 전송 목록과 일치하지 않습니다.");
    }

    record SavedDocument(String name, long size) {}

    static SavedDocument savedDocument(ContentResolver resolver, Uri item, String requested) throws IOException {
        var columns = new String[]{OpenableColumns.DISPLAY_NAME, OpenableColumns.SIZE};
        try (var result = resolver.query(item, columns, null, null, null)) {
            if (result == null || !result.moveToFirst())
                throw new IOException("저장된 파일을 확인할 수 없습니다.");
            return new SavedDocument(displayName(result, requested), result.isNull(1) ? -1 : result.getLong(1));
        } catch (RuntimeException unavailable) {
            throw new IOException("저장된 파일을 확인할 수 없습니다.", unavailable);
        }
    }

    static Uri get(Context context) {
        String value = context.getSharedPreferences("fw3-options", Context.MODE_PRIVATE).getString(KEY, "");
        return value.isEmpty() ? null : Uri.parse(value);
    }

    static void configureAsync(Context context, Uri folder, int flags, Consumer<Exception> done) {
        var app = context.getApplicationContext();
        changes.execute(() -> {
            Exception failure = null;
            try { configure(app, folder, flags); }
            catch (Exception error) { failure = error; }
            done.accept(failure);
        });
    }

    static void configure(Context context, Uri folder, int flags) throws IOException {
        boolean retained = false;
        try {
            if (folder != null) {
                if ((flags & (READ | WRITE)) != (READ | WRITE))
                    throw new IOException("선택한 폴더의 읽기·쓰기 권한이 필요합니다.");
                synchronized (GRANTS) {
                    context.getContentResolver().takePersistableUriPermission(folder, READ | WRITE);
                    inUse.merge(folder, 1, Integer::sum);
                    retained = true;
                }
                validate(context, folder);
            }
            synchronized (GRANTS) {
                var preferences = context.getSharedPreferences("fw3-options", Context.MODE_PRIVATE);
                String previous = preferences.getString(KEY, "");
                if (!preferences.edit().putString(KEY, folder == null ? "" : folder.toString()).commit()) {
                    preferences.edit().putString(KEY, previous).commit();
                    throw new IOException("다운로드 위치를 저장하지 못했습니다.");
                }
            }
        } finally {
            synchronized (GRANTS) {
                if (retained) releaseUse(folder);
                releaseUnused(context);
            }
        }
    }

    static void clearUnusedAsync(Context context) {
        var app = context.getApplicationContext();
        changes.execute(() -> {
            synchronized (GRANTS) { releaseUnused(app); }
        });
    }

    static Location acquire(Context context) {
        var app = context.getApplicationContext();
        synchronized (GRANTS) {
            var folder = get(app);
            if (folder != null) inUse.merge(folder, 1, Integer::sum);
            return new Location(app, folder);
        }
    }

    static final class Location implements AutoCloseable {
        private final Context context;
        private final Uri folder;
        private boolean closed;

        private Location(Context context, Uri folder) { this.context = context; this.folder = folder; }
        Uri folder() { return folder; }

        @Override public void close() {
            synchronized (GRANTS) {
                if (closed || folder == null) return;
                closed = true;
                if (releaseUse(folder) && !folder.equals(get(context))) releaseUnused(context);
            }
        }
    }

    private static boolean releaseUse(Uri folder) {
        int count = inUse.get(folder);
        if (count == 1) {
            inUse.remove(folder);
            return true;
        }
        inUse.put(folder, count - 1);
        return false;
    }

    private static void releaseUnused(Context context) {
        var resolver = context.getContentResolver();
        var configured = get(context);
        // Download locations are the only tree grants Transfer persists. Send pickers use temporary grants.
        final List<UriPermission> grants;
        try { grants = resolver.getPersistedUriPermissions(); }
        catch (RuntimeException unavailable) {
            android.util.Log.w("FW3File", "Unable to query download location grants", unavailable);
            return;
        }
        for (var permission : grants) {
            var uri = permission.getUri();
            if (!DocumentsContract.isTreeUri(uri) || uri.equals(configured) || inUse.containsKey(uri)) continue;
            int flags = (permission.isReadPermission() ? READ : 0) | (permission.isWritePermission() ? WRITE : 0);
            if (flags == 0) continue;
            try { resolver.releasePersistableUriPermission(uri, flags); }
            catch (SecurityException unavailable) {
                android.util.Log.w("FW3File", "Unable to release an unused download location", unavailable);
            }
        }
    }

    static Uri document(Uri folder) {
        return DocumentsContract.buildDocumentUriUsingTree(folder, DocumentsContract.getTreeDocumentId(folder));
    }

    static String label(Context context, Uri folder) {
        if (folder == null) return DEFAULT_LABEL;
        String column = DocumentsContract.Document.COLUMN_DISPLAY_NAME;
        try (var result = context.getContentResolver().query(document(folder), new String[]{column}, null, null, null)) {
            if (result != null && result.moveToFirst() && !result.isNull(0)) return result.getString(0);
        } catch (RuntimeException inaccessible) {
            return "폴더에 접근할 수 없음";
        }
        return "선택한 폴더";
    }

    static void validate(Context context, Uri folder) throws IOException {
        String column = DocumentsContract.Document.COLUMN_FLAGS;
        try (var result = context.getContentResolver().query(document(folder), new String[]{column}, null, null, null)) {
            if (result != null && result.moveToFirst() &&
                (result.getInt(0) & DocumentsContract.Document.FLAG_DIR_SUPPORTS_CREATE) != 0) return;
        }
        throw new IOException("파일을 저장할 수 있는 폴더를 선택하세요.");
    }

    static String mime(String name) {
        int dot = name.lastIndexOf('.');
        String type = dot < 0 ? null : MimeTypeMap.getSingleton()
            .getMimeTypeFromExtension(name.substring(dot + 1).toLowerCase(Locale.ROOT));
        return type == null ? "application/octet-stream" : type;
    }
}
