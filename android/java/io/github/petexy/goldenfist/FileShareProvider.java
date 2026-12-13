package io.github.petexy.goldenfist;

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
 * The logs (files/logs/NAME) for the share sheet: content://io.github.petexy.goldenfist.files/NAME, read only, to
 * an app the player shares with (a grant per share). Nothing else of the app's storage.
 */
public class FileShareProvider extends ContentProvider {
    static final String AUTHORITY = "io.github.petexy.goldenfist.files";

    static Uri uri(File log) {
        return new Uri.Builder().scheme("content").authority(AUTHORITY).appendPath(log.getName()).build();
    }

    private File file(Uri uri) throws FileNotFoundException {
        final Context c = getContext();
        final String name = uri.getLastPathSegment();
        if (c == null || name == null || name.contains("/") || name.startsWith(".")) throw new FileNotFoundException();
        final File f = new File(Storage.logs(c), name);
        if (!f.isFile()) throw new FileNotFoundException(name);
        return f;
    }

    @Override
    public boolean onCreate() {
        return true;
    }

    @Override
    public ParcelFileDescriptor openFile(Uri uri, String mode) throws FileNotFoundException {
        if (!"r".equals(mode)) throw new SecurityException("read only");
        return ParcelFileDescriptor.open(file(uri), ParcelFileDescriptor.MODE_READ_ONLY);
    }

    @Override
    public Cursor query(Uri uri, String[] projection, String selection, String[] args, String order) {
        final File f;
        try {
            f = file(uri);
        } catch (FileNotFoundException e) {
            return null;
        }
        final String[] columns = projection != null ? projection : new String[] {OpenableColumns.DISPLAY_NAME, OpenableColumns.SIZE};
        final MatrixCursor cursor = new MatrixCursor(columns, 1);
        final Object[] row = new Object[columns.length];
        for (int i = 0; i < columns.length; ++i) {
            if (OpenableColumns.DISPLAY_NAME.equals(columns[i])) row[i] = f.getName();
            else if (OpenableColumns.SIZE.equals(columns[i])) row[i] = f.length();
        }
        cursor.addRow(row);
        return cursor;
    }

    @Override
    public String getType(Uri uri) {
        return "text/plain";
    }

    @Override
    public Uri insert(Uri uri, ContentValues values) {
        throw new UnsupportedOperationException();
    }

    @Override
    public int delete(Uri uri, String selection, String[] args) {
        throw new UnsupportedOperationException();
    }

    @Override
    public int update(Uri uri, ContentValues values, String selection, String[] args) {
        throw new UnsupportedOperationException();
    }
}
