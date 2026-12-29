package org.tfarmada.recomp;

import android.content.ContentProvider;
import android.content.ContentValues;
import android.content.Context;
import android.database.Cursor;
import android.database.MatrixCursor;
import android.net.Uri;
import android.os.ParcelFileDescriptor;
import android.provider.OpenableColumns;

import java.io.File;
import java.io.FileNotFoundException;

/**
 * The new version the game downloaded (SetupFiles.download), handed to Android's installer: apps do not open each other's files,
 * they lend them. One file, only to read, and only to whom the app gives its address.
 */
public class UpdateFile extends ContentProvider {
    static final String TYPE = "application/vnd.android.package-archive";
    private static final String NAME = "Transformers-Armada.apk";

    static File file(Context c) {
        return new File(c.getExternalFilesDir(null), "runs/update/" + NAME);
    }

    static Uri address(Context c) {
        return new Uri.Builder().scheme("content").authority(c.getPackageName() + ".update").appendPath(NAME).build();
    }

    @Override
    public boolean onCreate() {
        return true;
    }

    @Override
    public String getType(Uri uri) {
        return TYPE;
    }

    @Override
    public ParcelFileDescriptor openFile(Uri uri, String mode) throws FileNotFoundException {
        if (!"r".equals(mode)) {
            throw new FileNotFoundException("only to read");
        }
        return ParcelFileDescriptor.open(file(getContext()), ParcelFileDescriptor.MODE_READ_ONLY);
    }

    @Override
    public Cursor query(Uri uri, String[] columns, String selection, String[] arguments, String order) {
        String[] asked = columns != null ? columns : new String[] {OpenableColumns.DISPLAY_NAME, OpenableColumns.SIZE};
        Object[] row = new Object[asked.length];
        for (int i = 0; i < asked.length; ++i) {
            row[i] = OpenableColumns.DISPLAY_NAME.equals(asked[i]) ? NAME : OpenableColumns.SIZE.equals(asked[i]) ? file(getContext()).length() : null;
        }
        MatrixCursor answer = new MatrixCursor(asked, 1);
        answer.addRow(row);
        return answer;
    }

    @Override
    public Uri insert(Uri uri, ContentValues values) {
        throw new UnsupportedOperationException();
    }

    @Override
    public int delete(Uri uri, String selection, String[] arguments) {
        throw new UnsupportedOperationException();
    }

    @Override
    public int update(Uri uri, ContentValues values, String selection, String[] arguments) {
        throw new UnsupportedOperationException();
    }
}
