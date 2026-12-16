package io.github.petexy.goldenfist;

import android.app.Service;
import android.content.Intent;
import android.os.Binder;
import android.os.IBinder;
import android.system.Os;
import android.util.Log;

import java.io.File;
import java.io.FileOutputStream;
import java.nio.charset.StandardCharsets;

/**
 * The launcher's "Prepare shaders before playing", its step before Play: `ttt2 --precompile` (the shaders' record
 * the game keeps in its data, translated again, compiled and made into the shader and pipeline caches) in the app's
 * ":shaders" process, the game program loaded there with the Vulkan driver the game takes (GameActivity.chooseDriver:
 * the pipeline cache is that driver's) and the game's own folders. Its lines go to files/logs/shaders.log and its end
 * to shaders.status ("running", then "exit N"), which the launcher follows; then the game starts. A process of its
 * own: the game's runtime starts once per process, and the game's own process starts afresh after it.
 */
public class ShadersService extends Service {
    private static final String TAG = "GoldenFist";

    // libttt2.so (runtime/src/android/app.cpp): `ttt2 --precompile` with that driver (handle 0: the phone's own).
    private static native int precompile(long driver, String name);

    private Thread worker;

    // (The launcher binds it while in front, for the cores its process may use: LauncherActivity.bindShaders.)
    @Override
    public IBinder onBind(Intent intent) {
        return new Binder();
    }

    @Override
    public int onStartCommand(Intent intent, int flags, int startId) {
        if (worker == null) {
            worker = new Thread(this::run, "shaders");
            worker.start();
        }
        return START_NOT_STICKY;
    }

    private void run() {
        status("running");
        int code = 1;
        try {
            final File lib = Storage.library(this);
            if (!lib.isFile()) throw new IllegalStateException("there is no game program");
            if (lib.canWrite() && !lib.setReadOnly()) Log.w(TAG, "cannot make " + lib + " read-only");
            // (The game's folders, as GameActivity gives them: the record is in its data, the caches in the app's.)
            final File home = Storage.home(this);
            for (File f : new File[] {home, new File(home, "config"), new File(home, "data"), Storage.logs(this)}) f.mkdirs();
            Os.setenv("HOME", home.getAbsolutePath(), true);
            Os.setenv("XDG_CONFIG_HOME", new File(home, "config").getAbsolutePath(), true);
            Os.setenv("XDG_DATA_HOME", new File(home, "data").getAbsolutePath(), true);
            Os.setenv("XDG_CACHE_HOME", getCacheDir().getAbsolutePath(), true);
            Os.setenv("TTT2_LOG_FILE", Storage.shadersLog(this).getAbsolutePath(), true);
            Os.setenv("TTT2_APP_INFO", Storage.appInfo(this), true);
            final GameActivity.Driver driver = GameActivity.chooseDriver(this, true);
            Log.i(TAG, "shaders: Vulkan: " + driver.said);
            System.load(lib.getAbsolutePath());
            code = precompile(driver.handle, driver.name);
        } catch (Throwable e) {
            Log.e(TAG, "shaders: " + e);
            try (FileOutputStream f = new FileOutputStream(Storage.shadersLog(this), true)) {
                f.write(("@error " + e.getMessage() + "\n").getBytes(StandardCharsets.UTF_8));
            } catch (Exception ignored) {
                // (the status still says how it ended)
            }
        }
        Log.i(TAG, "shaders: ended (" + code + ")");
        status("exit " + code);
        stopSelf();
        System.exit(0);
    }

    private void status(String text) {
        try {
            final File file = Storage.shadersStatus(this);
            file.getParentFile().mkdirs();
            final File part = new File(file.getPath() + ".part");
            try (FileOutputStream f = new FileOutputStream(part)) {
                f.write(text.getBytes(StandardCharsets.UTF_8));
            }
            part.renameTo(file);
        } catch (Exception e) {
            Log.w(TAG, "shaders: no status: " + e);
        }
    }
}
