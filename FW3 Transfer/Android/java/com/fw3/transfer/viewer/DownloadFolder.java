package com.fw3.transfer.viewer;

import android.content.Context;
import android.net.Uri;
import android.provider.DocumentsContract;
import android.webkit.MimeTypeMap;
import java.io.IOException;
import java.util.Locale;

final class DownloadFolder {
    private static final String KEY = "downloadTree";
    static final String DEFAULT_LABEL = "다운로드 / FW3 Transfer";

    static Uri get(Context context) {
        String value = context.getSharedPreferences("fw3-options", Context.MODE_PRIVATE).getString(KEY, "");
        return value.isEmpty() ? null : Uri.parse(value);
    }

    static void set(Context context, Uri folder) {
        context.getSharedPreferences("fw3-options", Context.MODE_PRIVATE).edit()
            .putString(KEY, folder == null ? "" : folder.toString()).apply();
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
