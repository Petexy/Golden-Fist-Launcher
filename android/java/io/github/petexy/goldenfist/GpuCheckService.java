package io.github.petexy.goldenfist;

import android.app.Service;
import android.content.Intent;
import android.os.IBinder;
import android.util.Log;

import java.io.File;
import java.io.FileOutputStream;
import java.nio.charset.StandardCharsets;

/**
 * What the phone's Vulkan drivers offer of what the game needs, and the ways the game would take around what they
 * lack (libttt2check.so, the rules of the game's renderer), with the driver the game's activity would choose
 * (GameActivity.chooseDriver: Turnip on the Adreno GPUs it runs, else the phone's own). In the ":check" process: a
 * driver that crashes ends only it. The report goes to files/logs/gpu-check.txt, which the launcher shows and shares;
 * the process ends after it. adb can start it on a test phone: `am startservice -n PACKAGE/.GpuCheckService`.
 */
public class GpuCheckService extends Service {
    private static final String TAG = "GoldenFist";

    /** The report of the driver `driver` names: "" the phone's own, else a dlopen handle of a Vulkan loader. */
    static native String report(long driver, String name);

    @Override
    public IBinder onBind(Intent intent) {
        return null;
    }

    @Override
    public int onStartCommand(Intent intent, int flags, int startId) {
        new Thread(this::check, "gpu-check").start();
        return START_NOT_STICKY;
    }

    private void check() {
        final StringBuilder out = new StringBuilder(Storage.appInfo(this)).append('\n');
        try {
            System.loadLibrary("ttt2check");
            out.append(report(0, "")).append('\n');
            final GameActivity.Driver d = GameActivity.chooseDriver(this);
            if (d.handle != 0) {
                out.append("\n== ").append(d.name).append(" (the driver the game takes)\n").append(report(d.handle, d.name));
            }
            out.append("\nThe game takes: ").append(d.said).append('\n');
        } catch (Throwable e) {
            out.append("The check could not run: ").append(e).append('\n');
        }
        final String result = out.toString();
        for (String line : result.split("\n")) Log.i(TAG, "gpu check: " + line);
        try {
            final File file = Storage.gpuReport(this);
            file.getParentFile().mkdirs();
            final File part = new File(file.getPath() + ".part");
            try (FileOutputStream f = new FileOutputStream(part)) {
                f.write(result.getBytes(StandardCharsets.UTF_8));
            }
            part.renameTo(file);
        } catch (Exception e) {
            Log.w(TAG, "gpu check: not saved: " + e);
        }
        stopSelf();
        System.exit(0);
    }
}
