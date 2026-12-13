package io.github.petexy.goldenfist;

import android.app.Activity;
import android.content.Intent;
import android.database.Cursor;
import android.net.Uri;
import android.os.Build;
import android.os.Bundle;
import android.os.Handler;
import android.os.Looper;
import android.provider.OpenableColumns;
import android.text.format.DateFormat;
import android.util.Log;
import android.widget.Button;
import android.widget.LinearLayout;
import android.widget.TextView;
import android.widget.Toast;

import java.io.File;
import java.io.FileInputStream;
import java.io.FileOutputStream;
import java.io.IOException;
import java.io.InputStream;
import java.io.OutputStream;
import java.util.ArrayList;
import java.util.List;

/**
 * The launcher: the player's own .wua (chosen once through the system's picker, read in place, never copied), the
 * game program built from it, Play, the GPU check and the logs to share. Touch or a controller's D-pad and A.
 */
public class LauncherActivity extends Activity {
    private static final String TAG = "GoldenFist";
    private static final int CHOOSE_GAME = 1, IMPORT_PROGRAM = 2, SAVE_LOG = 3;

    private TextView gameText, programText, lastRunText;
    private Button play;

    @Override
    protected void onCreate(Bundle savedInstanceState) {
        super.onCreate(savedInstanceState);
        final LinearLayout page = Ui.page(this, getString(R.string.app_name));
        play = Ui.button(this, "Play " + getString(R.string.game_name), v -> play());
        page.addView(play);
        gameText = Ui.text(this, "");
        page.addView(gameText);
        page.addView(Ui.button(this, "Choose your game (.wua)", v -> {
            final Intent pick = new Intent(Intent.ACTION_OPEN_DOCUMENT);
            pick.addCategory(Intent.CATEGORY_OPENABLE);
            pick.setType("*/*");
            pick.addFlags(Intent.FLAG_GRANT_READ_URI_PERMISSION | Intent.FLAG_GRANT_PERSISTABLE_URI_PERMISSION);
            startActivityForResult(pick, CHOOSE_GAME);
        }));
        programText = Ui.text(this, "");
        page.addView(programText);
        page.addView(Ui.button(this, "Import a game program built on a PC (libttt2.so)", v -> {
            final Intent pick = new Intent(Intent.ACTION_OPEN_DOCUMENT);
            pick.addCategory(Intent.CATEGORY_OPENABLE);
            pick.setType("*/*");
            startActivityForResult(pick, IMPORT_PROGRAM);
        }));
        page.addView(Ui.button(this, "GPU check", v -> startActivity(new Intent(this, GpuCheckActivity.class))));
        lastRunText = Ui.text(this, "");
        page.addView(lastRunText);
        page.addView(Ui.button(this, "Share the game's log", v -> Ui.share(this, Storage.gameLog(this), "game log")));
        page.addView(Ui.button(this, "Save the game's log in a folder", v -> {
            final Intent save = new Intent(Intent.ACTION_CREATE_DOCUMENT);
            save.addCategory(Intent.CATEGORY_OPENABLE);
            save.setType("text/plain");
            save.putExtra(Intent.EXTRA_TITLE, "game.log");
            startActivityForResult(save, SAVE_LOG);
        }));
        page.addView(Ui.button(this, "Share the GPU check's report", v -> Ui.share(this, Storage.gpuReport(this), "GPU check")));
        setContentView(Ui.scroll(this, page));
        play.requestFocus();
    }

    // (A game program pushed while the launcher is on screen: looked for every two seconds meanwhile.)
    private final Handler looker = new Handler(Looper.getMainLooper());
    private final Runnable look = new Runnable() {
        @Override
        public void run() {
            takeDroppedProgram();
            looker.postDelayed(this, 2000);
        }
    };

    @Override
    protected void onResume() {
        super.onResume();
        refresh();
        look.run();
    }

    @Override
    protected void onPause() {
        super.onPause();
        looker.removeCallbacks(look);
    }

    /**
     * A game program a PC put into the app's own folder on the shared storage, where adb may write without root or
     * run-as (some phones' systems refuse run-as): `adb push libttt2.so /sdcard/Android/data/PACKAGE/files/`. Taken in
     * as an import is, then removed from there.
     */
    private long droppedSize = -1, droppedTime = -1;

    private void takeDroppedProgram() {
        final File folder = getExternalFilesDir(null); // (made if missing: adb can then push into it)
        if (folder == null || importing) return;
        final File dropped = new File(folder, "libttt2.so");
        if (!dropped.isFile()) return;
        // (Taken once it is the same at two looks: adb writes it in place, over a phone's Wi-Fi for a while.)
        final long size = dropped.length(), time = dropped.lastModified();
        if (size != droppedSize || time != droppedTime) {
            droppedSize = size;
            droppedTime = time;
            return;
        }
        droppedSize = droppedTime = -1;
        Log.i(TAG, "a game program in " + dropped + ": taking it in");
        importProgram(() -> new FileInputStream(dropped), dropped);
    }

    private void refresh() {
        final Uri game = Storage.game(this);
        if (game == null) {
            gameText.setText("Game: not chosen yet. Choose your own copy's .wua (the app reads it where it is).");
        } else {
            String name = null;
            long size = -1;
            try (Cursor c = getContentResolver().query(game, new String[] {OpenableColumns.DISPLAY_NAME, OpenableColumns.SIZE},
                                                       null, null, null)) {
                if (c != null && c.moveToFirst()) {
                    name = c.getString(0);
                    size = c.isNull(1) ? -1 : c.getLong(1);
                }
            } catch (Exception e) {
                Log.w(TAG, "the chosen game: " + e);
            }
            gameText.setText(name == null ? "Game: the chosen file can no longer be read: choose it again."
                                          : "Game: " + name + (size >= 0 ? String.format(" (%.1f GB)", size / 1e9) : ""));
        }
        final File lib = Storage.library(this);
        programText.setText(lib.isFile()
                ? String.format("Game program: libttt2.so, %.0f MB, from %s", lib.length() / 1e6,
                                DateFormat.format("yyyy-MM-dd HH:mm", lib.lastModified()))
                : "Game program: none yet. Build it on a PC from your .wua (tools/android/build.sh) and import it, or put it"
                  + " into Android/data/" + getPackageName() + "/files/ (adb push): the launcher takes it from there.");
        play.setEnabled(game != null && lib.isFile());
        lastRunText.setText(lastRun());
    }

    /** The end of the last run's log: how it ended (the runtime's own last lines, without its regular reports). */
    private String lastRun() {
        final File log = Storage.gameLog(this);
        final String text = log.isFile() ? Storage.read(log, 64 * 1024) : null;
        if (text == null) return "Last run: none yet.";
        final String[] lines = text.split("\n");
        final List<String> last = new ArrayList<>();
        for (int i = lines.length - 1; i >= 0 && last.size() < 6; --i) {
            final String line = lines[i];
            if (line.trim().isEmpty() || line.startsWith("entry:") || line.startsWith("ttt2: gpu: ")
                    || line.startsWith("ttt2: cpu: ") || line.startsWith("ttt2: present: ")
                    || line.startsWith("ttt2: audio: output backlog")) continue;
            last.add(0, line);
        }
        final boolean ended = text.contains("ttt2: the game ended (0)") || Storage.leftMark(this).isFile();
        return (ended ? "Last run: ended normally. " : "Last run (" + DateFormat.format("yyyy-MM-dd HH:mm", log.lastModified()) +
                "), its last lines:\n") + (ended ? "" : String.join("\n", last));
    }

    private void play() {
        if (Storage.game(this) == null || !Storage.library(this).isFile()) {
            refresh();
            return;
        }
        startActivity(new Intent(this, GameActivity.class));
    }

    @Override
    protected void onActivityResult(int request, int result, Intent data) {
        super.onActivityResult(request, result, data);
        if (result != RESULT_OK || data == null || data.getData() == null) return;
        final Uri uri = data.getData();
        if (request == CHOOSE_GAME) {
            try {
                getContentResolver().takePersistableUriPermission(uri, Intent.FLAG_GRANT_READ_URI_PERMISSION);
            } catch (SecurityException e) {
                Log.w(TAG, "no lasting permission for " + uri + ": " + e);
            }
            Storage.settings(this).edit().putString("game", uri.toString()).apply();
            Log.i(TAG, "game chosen: " + uri);
            refresh();
        } else if (request == IMPORT_PROGRAM) {
            if (!importing) importProgram(() -> getContentResolver().openInputStream(uri), null);
        } else if (request == SAVE_LOG) {
            try (InputStream in = new FileInputStream(Storage.gameLog(this));
                 OutputStream out = getContentResolver().openOutputStream(uri, "wt")) {
                Storage.copy(in, out);
                Toast.makeText(this, "Saved", Toast.LENGTH_SHORT).show();
            } catch (Exception e) {
                Toast.makeText(this, "Not saved: " + e.getMessage(), Toast.LENGTH_LONG).show();
            }
        }
    }

    private interface Source {
        InputStream open() throws IOException;
    }
    private boolean importing;

    /**
     * A game program from elsewhere into the app's storage, if it is one for this phone's processor; `dropped`: the
     * file it came from in the app's shared-storage folder, removed afterwards (also when refused: not taken again).
     */
    private void importProgram(Source source, File dropped) {
        importing = true;
        programText.setText("Game program: importing...");
        new Thread(() -> {
            String said;
            final File lib = Storage.library(this), part = new File(lib.getParentFile(), "libttt2.so.part");
            try {
                lib.getParentFile().mkdirs();
                long size;
                try (InputStream in = source.open(); OutputStream out = new FileOutputStream(part)) {
                    if (in == null) throw new IOException("the file cannot be read");
                    size = Storage.copy(in, out);
                }
                // Its ELF header (64-bit, little-endian): a shared object for this phone's processor, and whole:
                // the section table, which the linker writes last, ends within the file (a copy cut short does not).
                final java.nio.ByteBuffer head = java.nio.ByteBuffer.allocate(64).order(java.nio.ByteOrder.LITTLE_ENDIAN);
                try (InputStream in = new FileInputStream(part)) {
                    if (in.read(head.array()) != 64) throw new IllegalArgumentException("too short");
                }
                final boolean arm = Build.SUPPORTED_ABIS[0].equals("arm64-v8a");
                if (head.getInt(0) != 0x464C457F || head.get(4) != 2 || head.get(5) != 1 || head.getShort(16) != 3) {
                    throw new IllegalArgumentException("not a shared object (libttt2.so)");
                }
                if (head.getShort(18) != (arm ? 183 : 62)) {
                    throw new IllegalArgumentException("built for another processor than this phone's " + Build.SUPPORTED_ABIS[0]);
                }
                final long end = head.getLong(0x28) + (long) (head.getShort(0x3C) & 0xFFFF) * (head.getShort(0x3A) & 0xFFFF);
                if (end > size) {
                    throw new IllegalArgumentException(String.format("incomplete (%.0f of %.0f MB)", size / 1e6, end / 1e6));
                }
                if (lib.exists() && !lib.delete()) throw new IllegalStateException("the old one cannot be replaced");
                if (!part.renameTo(lib)) throw new IllegalStateException("cannot be put in place");
                lib.setReadOnly();
                said = String.format("Imported (%.0f MB)", size / 1e6);
            } catch (Exception e) {
                part.delete();
                said = "Not imported: " + e.getMessage();
            }
            if (dropped != null && !dropped.delete()) Log.w(TAG, "cannot remove " + dropped);
            final String shown = said;
            Log.i(TAG, "import: " + shown);
            runOnUiThread(() -> {
                importing = false;
                Toast.makeText(this, shown, Toast.LENGTH_LONG).show();
                refresh();
            });
        }, "import").start();
    }
}
