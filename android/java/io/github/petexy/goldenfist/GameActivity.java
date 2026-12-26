package io.github.petexy.goldenfist;

import android.net.Uri;
import android.os.Bundle;
import android.os.ParcelFileDescriptor;
import android.os.SystemClock;
import android.system.Os;
import android.util.Log;
import android.util.DisplayMetrics;
import android.view.InputDevice;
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
    private Texts texts = new Texts(null);

    @Override
    protected void onCreate(Bundle savedInstanceState) {
        prepare();
        super.onCreate(savedInstanceState);
        // (Started again by the launcher after a custom driver ended the game's start: why, over the game.)
        final String message = getIntent() == null ? null : getIntent().getStringExtra("message");
        if (message != null && !message.isEmpty()) Toast.makeText(this, message, Toast.LENGTH_LONG).show();
    }

    /** The game's file, its .wua as an open file and its environment, before SDL loads anything. */
    private void prepare() {
        texts = Texts.of(getIntent()); // (the launcher's, in its language)
        final File lib = Storage.library(this);
        if (!lib.isFile()) {
            problem = texts.get("android.game_no_program",
                                "There is no game program: install the game in the launcher first.");
            return;
        }
        // (Android 14 and newer refuse to load code from a file the app can write.)
        if (lib.canWrite() && !lib.setReadOnly()) Log.w(TAG, "cannot make " + lib + " read-only");
        library = lib.getAbsolutePath();
        final Uri game = Storage.game(this);
        if (game == null) {
            problem = texts.get("app.android_choose_game", "Choose the game's .wua first.");
            return;
        }
        try {
            final ParcelFileDescriptor file = getContentResolver().openFileDescriptor(game, "r");
            if (file == null) throw new IllegalStateException("the provider gave no file");
            // (Kept open for the game's whole run: the runtime reads through it.)
            arguments = new String[] {"/proc/self/fd/" + file.detachFd()};
        } catch (Exception e) {
            problem = texts.get("android.game_cannot_open",
                                "The chosen game cannot be opened ({error}): choose it again in the launcher.",
                                "error", String.valueOf(e.getMessage()));
            return;
        }
        try {
            final File home = Storage.home(this), logs = Storage.logs(this);
            for (File f : new File[] {home, new File(home, "config"), new File(home, "data"), logs}) f.mkdirs();
            final File log = Storage.gameLog(this);
            if (log.isFile()) log.renameTo(Storage.previousLog(this));
            Storage.leftMark(this).delete();
            DriverStore.takenMark(this).delete();
            Os.setenv("HOME", home.getAbsolutePath(), true);
            Os.setenv("XDG_CONFIG_HOME", new File(home, "config").getAbsolutePath(), true);
            Os.setenv("XDG_DATA_HOME", new File(home, "data").getAbsolutePath(), true);
            Os.setenv("XDG_CACHE_HOME", getCacheDir().getAbsolutePath(), true);
            Os.setenv("TTT2_LOG_FILE", log.getAbsolutePath(), true);
            Os.setenv("TTT2_APP_INFO", Storage.appInfo(this), true);
            Os.setenv("TTT2_FULLSCREEN", "1", true);
            // The screen's own pixels an inch, for the on-screen gamepad's millimetres (host/touch_pad.h).
            final DisplayMetrics metrics = getResources().getDisplayMetrics();
            Os.setenv("TTT2_SCREEN_DPI", String.valueOf((metrics.xdpi + metrics.ydpi) / 2), true);
            final File extra = Storage.extraEnvironment(this);
            if (extra.isFile()) {
                for (String line : new String(Files.readAllBytes(extra.toPath()), StandardCharsets.UTF_8).split("\n")) {
                    final int eq = line.indexOf('=');
                    if (eq > 0 && !line.startsWith("#")) Os.setenv(line.substring(0, eq).trim(), line.substring(eq + 1).trim(), true);
                }
            }
        } catch (Exception e) {
            problem = texts.get("android.game_folders", "The game's folders cannot be made ready: {error}",
                                "error", String.valueOf(e.getMessage()));
        }
        Log.i(TAG, "game " + library + " " + String.join(" ", arguments));
    }

    @Override
    public void loadLibraries() {
        if (problem != null) throw new UnsatisfiedLinkError(problem);
        final Driver driver = chooseDriver(this, true);
        Log.i(TAG, "Vulkan: " + driver.said);
        // (The launcher reads it when the game ends: a custom driver that stopped the game's start is left for
        // Automatic.)
        if (driver.key.startsWith("custom-")) {
            try (java.io.OutputStream out = new java.io.FileOutputStream(DriverStore.takenMark(this))) {
                out.write(("custom:" + driver.key.substring(7) + " " + driver.name).getBytes(StandardCharsets.UTF_8));
            } catch (java.io.IOException e) {
                Log.w(TAG, "driver: no mark: " + e);
            }
            watchFirstPicture();
        }
        // (A custom driver that did not start now, or in the shaders' process just before: a short line over the game,
        // as Android cuts a toast to two lines; the launcher says why.)
        final String[] note = DriverStore.unshownFallback(this);
        if (note != null) {
            final String shown = texts.get("android.driver_toast", "{name} did not start: the game runs on Automatic.",
                                           "name", note[0]);
            runOnUiThread(() -> Toast.makeText(this, shown, Toast.LENGTH_LONG).show());
        }
        System.load(library);
        if (driver.handle != 0) {
            try {
                useVulkanDriver(driver.handle, driver.name);
            } catch (UnsatisfiedLinkError e) {
                Log.w(TAG, "the game program cannot take another driver (built before it could): the phone's own");
            }
        }
    }

    /**
     * A custom driver whose swapchain Android's Vulkan loader cannot make (it makes it from the driver's gralloc
     * answers) leaves the game black, running: the game's log says "no swapchain" before any swapchain. Then the game
     * ends as if it had stopped (no left mark): the launcher, in front again, reads the driver's mark and the log, sets
     * Vulkan driver back to Automatic and starts the game again on it, saying why.
     */
    private void watchFirstPicture() {
        final File log = Storage.gameLog(this);
        final Thread watcher = new Thread(() -> {
            final long until = SystemClock.uptimeMillis() + 120_000;
            while (SystemClock.uptimeMillis() < until) {
                SystemClock.sleep(250);
                final String text = firstOf(log, 256 << 10);
                if (text.contains("ttt2: GPU: swapchain ")) return;
                if (text.contains("ttt2: GPU: no swapchain ")) {
                    Log.w(TAG, "Vulkan: the custom driver made no swapchain: the game ends, the launcher starts it on Automatic");
                    runOnUiThread(this::finish);
                    return;
                }
            }
        }, "first picture");
        watcher.setDaemon(true);
        watcher.start();
    }

    /** At most `limit` bytes from the start of `file` ("" when it cannot be read). */
    private static String firstOf(File file, int limit) {
        try (java.io.FileInputStream in = new java.io.FileInputStream(file)) {
            final byte[] bytes = new byte[limit];
            int n = 0;
            for (int r; n < limit && (r = in.read(bytes, n, limit - n)) > 0;) n += r;
            return new String(bytes, 0, n, StandardCharsets.ISO_8859_1);
        } catch (java.io.IOException e) {
            return "";
        }
    }

    /** The Vulkan driver the game takes on this phone: handle 0 for the phone's own; `said` for the logs. */
    static final class Driver {
        final long handle;
        final String name, said;
        /** Whose pipelines (DriverStore.pipelinesFor): turnip, system or custom-ID. */
        final String key;
        /** A custom driver that did not start, this start: its name and why (the game took Automatic). */
        String[] fellBack;
        /** The choice it was taken for (android.ini vulkan_driver). */
        String setting = "";

        Driver(long handle, String name, String said, String key) {
            this.handle = handle;
            this.name = name;
            this.said = said;
            this.key = key;
        }
    }

    // libttt2driver.so (ARM64): Turnip through libadrenotools, see runtime/src/android/driver.cpp.
    private static native String openTurnip(String folder, long[] handle);
    // libttt2.so (runtime/src/android/app.cpp): the driver handed to the game before it starts.
    private static native void useVulkanDriver(long handle, String name);

    /**
     * The driver Settings > Launcher > Vulkan driver names (android.ini vulkan_driver): auto (the default), system or
     * custom:ID (one the player installed: DriverStore). `start`: for the game's start (its ":game" or ":shaders"
     * process): a custom driver is tried as the game makes its device, and if it fails the game takes Automatic,
     * Vulkan driver is set back to it and the launcher is told (DriverStore.fellBack); the driver's own pipeline
     * cache is put in place. Without `start` (the GPU check) nothing is changed.
     */
    static Driver chooseDriver(android.content.Context c, boolean start) {
        final String setting = Storage.appSetting(c, "vulkan_driver", "auto");
        Driver chosen;
        if (setting.startsWith("custom:")) {
            final String id = setting.substring(7);
            final DriverStore.Opened o = DriverStore.open(c, id, DriverStore.read(DriverStore.info(c, id)), start ? 2 : 1);
            if (o.handle != 0) {
                chosen = new Driver(o.handle, o.gameName, o.said, "custom-" + id);
            } else {
                if (start) DriverStore.fellBack(c, o.name, o.why);
                final Driver auto = automatic(c);
                chosen = new Driver(auto.handle, auto.name, auto.said + " (the custom driver \"" + o.name + "\" did not start: "
                                                            + o.why + ")", auto.key);
                chosen.fellBack = new String[] {o.name, o.why};
            }
        } else if (setting.equals("system")) {
            chosen = new Driver(0, "", "the phone's own driver (chosen in Settings)", "system");
        } else {
            chosen = automatic(c);
        }
        if (start) DriverStore.pipelinesFor(c, chosen.key);
        // (Another word is Automatic, as the launcher reads it.)
        chosen.setting = setting.equals("system") || setting.startsWith("custom:") ? setting : "auto";
        return chosen;
    }

    /**
     * Automatic: Turnip (Mesa's driver for Adreno GPUs, in the app) where it runs this GPU; else the phone's own
     * driver, whose gaps the game's renderer works around where it can.
     */
    static Driver automatic(android.content.Context c) {
        final String folder = c.getApplicationInfo().nativeLibraryDir;
        if (!new File(folder, "libvulkan_freedreno.so").isFile()) {
            return new Driver(0, "", "the phone's own driver (this app has no Turnip for " + android.os.Build.SUPPORTED_ABIS[0] + ")", "system");
        }
        if (!new File("/dev/kgsl-3d0").exists()) {
            return new Driver(0, "", "the phone's own driver (no Adreno GPU: Turnip runs only those)", "system");
        }
        try {
            System.loadLibrary("ttt2driver");
            final long[] handle = new long[1];
            final String found = openTurnip(folder, handle);
            if (handle[0] != 0) return new Driver(handle[0], "Turnip (libadrenotools)", "Turnip through libadrenotools: " + found, "turnip");
            return new Driver(0, "", "the phone's own driver (Turnip: " + found + ")", "system");
        } catch (Throwable e) {
            return new Driver(0, "", "the phone's own driver (Turnip could not be tried: " + e + ")", "system");
        }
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
     * While the on-screen gamepad is shown (the game says, host/window.cpp): a finger's moves reach the game as they
     * come, not bunched once a frame as Android hands them to views.
     */
    public void setUnbufferedTouch(final boolean on) {
        runOnUiThread(() -> {
            if (mSurface != null && android.os.Build.VERSION.SDK_INT >= 30) {
                mSurface.requestUnbufferedDispatch(on ? InputDevice.SOURCE_CLASS_POINTER : 0);
                Log.i(TAG, "touch: " + (on ? "unbuffered (the on-screen gamepad is shown)" : "buffered"));
            }
        });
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
            Toast.makeText(this, texts.get("android.back_again", "Press back again to leave the game"),
                           Toast.LENGTH_SHORT).show();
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
