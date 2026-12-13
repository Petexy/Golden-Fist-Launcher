package io.github.petexy.goldenfist;

import android.net.Uri;
import android.os.Bundle;
import android.os.ParcelFileDescriptor;
import android.os.SystemClock;
import android.system.Os;
import android.util.Log;
import android.view.KeyEvent;
import android.widget.Toast;

import org.libsdl.app.SDLActivity;
import org.libsdl.app.SDLControllerManager;

import java.io.File;
import java.nio.charset.StandardCharsets;
import java.nio.file.Files;

/**
 * The game, in the app's ":game" process: SDL's activity around the game the player built (files/game/libttt2.so).
 * System.load()s it from the app's own storage (read-only: Android refuses code an app could still change), then
 * SDL starts its SDL_main on SDL's own thread with the .wua as an open file: /proc/self/fd/N, read in place.
 * The process ends with the game: the runtime is made to start once per process.
 */
public class GameActivity extends SDLActivity {
    private static final String TAG = "GoldenFist";
    private String library;
    private String[] arguments = new String[0];
    private String problem;
    private long backPressed;

    @Override
    protected void onCreate(Bundle savedInstanceState) {
        prepare();
        super.onCreate(savedInstanceState);
    }

    /** The game's file, its .wua as an open file and its environment, before SDL loads anything. */
    private void prepare() {
        final File lib = Storage.library(this);
        if (!lib.isFile()) {
            problem = "There is no game program: build it (or import one) in the launcher first.";
            return;
        }
        // (Android 14 and newer refuse to load code from a file the app can write.)
        if (lib.canWrite() && !lib.setReadOnly()) Log.w(TAG, "cannot make " + lib + " read-only");
        library = lib.getAbsolutePath();
        final Uri game = Storage.game(this);
        if (game == null) {
            problem = "No game chosen: choose your .wua in the launcher first.";
            return;
        }
        try {
            final ParcelFileDescriptor file = getContentResolver().openFileDescriptor(game, "r");
            if (file == null) throw new IllegalStateException("the provider gave no file");
            // (Kept open for the game's whole run: the runtime reads through it.)
            arguments = new String[] {"/proc/self/fd/" + file.detachFd()};
        } catch (Exception e) {
            problem = "The chosen game cannot be opened (" + e.getMessage() + "): choose it again in the launcher.";
            return;
        }
        try {
            final File home = Storage.home(this), logs = Storage.logs(this);
            for (File f : new File[] {home, new File(home, "config"), new File(home, "data"), logs}) f.mkdirs();
            final File log = Storage.gameLog(this);
            if (log.isFile()) log.renameTo(Storage.previousLog(this));
            Storage.leftMark(this).delete();
            Os.setenv("HOME", home.getAbsolutePath(), true);
            Os.setenv("XDG_CONFIG_HOME", new File(home, "config").getAbsolutePath(), true);
            Os.setenv("XDG_DATA_HOME", new File(home, "data").getAbsolutePath(), true);
            Os.setenv("XDG_CACHE_HOME", getCacheDir().getAbsolutePath(), true);
            Os.setenv("TTT2_LOG_FILE", log.getAbsolutePath(), true);
            Os.setenv("TTT2_APP_INFO", Storage.appInfo(this), true);
            Os.setenv("TTT2_FULLSCREEN", "1", true);
            final File extra = Storage.extraEnvironment(this);
            if (extra.isFile()) {
                for (String line : new String(Files.readAllBytes(extra.toPath()), StandardCharsets.UTF_8).split("\n")) {
                    final int eq = line.indexOf('=');
                    if (eq > 0 && !line.startsWith("#")) Os.setenv(line.substring(0, eq).trim(), line.substring(eq + 1).trim(), true);
                }
            }
        } catch (Exception e) {
            problem = "The game's folders cannot be made ready: " + e.getMessage();
        }
        Log.i(TAG, "game " + library + " " + String.join(" ", arguments));
    }

    @Override
    public void loadLibraries() {
        if (problem != null) throw new UnsatisfiedLinkError(problem);
        System.load(library);
    }

    @Override
    protected String getMainSharedObject() {
        return library;
    }

    @Override
    protected String[] getArguments() {
        return arguments;
    }

    /**
     * The system's back (the navigation bar's button or gesture, a keyboard's key) comes here: SDL would take it as a
     * key the game does not use, and the player could not leave. A controller's buttons stay the game's.
     */
    @Override
    public boolean dispatchKeyEvent(KeyEvent event) {
        if (event.getKeyCode() == KeyEvent.KEYCODE_BACK && !SDLControllerManager.isDeviceSDLJoystick(event.getDeviceId())) {
            if (event.getAction() == KeyEvent.ACTION_UP && !event.isCanceled()) onBackPressed();
            return true;
        }
        return super.dispatchKeyEvent(event);
    }

    /** Back twice (within two seconds) leaves the game; once only says so. */
    @Override
    public void onBackPressed() {
        final long now = SystemClock.uptimeMillis();
        if (now - backPressed < 2000) {
            Log.i(TAG, "back twice: leaving the game");
            try {
                Storage.leftMark(this).createNewFile();
            } catch (java.io.IOException e) {
                Log.w(TAG, "no mark for the launcher: " + e);
            }
            finish();
        } else {
            backPressed = now;
            Toast.makeText(this, "Press back again to leave the game", Toast.LENGTH_SHORT).show();
        }
    }

    @Override
    protected void onDestroy() {
        super.onDestroy();
        if (isFinishing()) {
            Log.i(TAG, "the game's activity is finished: its process ends");
            System.exit(0);
        }
    }
}
