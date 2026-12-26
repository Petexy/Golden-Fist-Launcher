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
 * (GameActivity.chooseDriver: Turnip on the Adreno GPUs it runs, else the phone's own; or the custom driver chosen).
 * In the ":check" process: a driver that crashes ends only it. The report goes to files/logs/gpu-check.txt, which the
 * launcher shows and shares, and reads for Settings > Display > Ray tracing ("Ray tracing on ..."); it runs the check
 * again when the report is from another version of the app or of another choice of driver. With "driver" = ID it checks a driver the player is installing instead
 * (DriverStore.checkInThisProcess: its driver.txt says what it found). One at a time, in the order asked; the
 * process ends after the last. adb can start it on a test phone: `am startservice -n PACKAGE/.GpuCheckService`.
 */
public class GpuCheckService extends Service {
    private static final String TAG = "GoldenFist";

    /** The report of the driver `driver` names: "" the phone's own, else a dlopen handle of a Vulkan loader. */
    static native String report(long driver, String name);

    private final java.util.concurrent.ExecutorService worker = java.util.concurrent.Executors.newSingleThreadExecutor();
    private final java.util.concurrent.atomic.AtomicInteger pending = new java.util.concurrent.atomic.AtomicInteger();

    @Override
    public IBinder onBind(Intent intent) {
        return null;
    }

    @Override
    public int onStartCommand(Intent intent, int flags, int startId) {
        final String driver = intent == null ? null : intent.getStringExtra("driver");
        pending.incrementAndGet();
        worker.execute(() -> {
            try {
                if (driver != null) DriverStore.checkInThisProcess(this, driver);
                else check();
            } catch (Throwable e) {
                Log.e(TAG, "gpu check: " + e);
            }
            // (The process ends after the last one, so that no driver stays loaded in it; one asked for meanwhile
            // keeps it.)
            if (pending.decrementAndGet() == 0) {
                try {
                    Thread.sleep(300);
                } catch (InterruptedException ignored) {
                    // (ends now)
                }
                if (pending.get() == 0) {
                    stopSelf();
                    System.exit(0);
                }
            }
        });
        return START_NOT_STICKY;
    }

    private void check() {
        final StringBuilder out = new StringBuilder(Storage.appInfo(this)).append('\n');
        try {
            System.loadLibrary("ttt2check");
            out.append(report(0, "")).append('\n');
            final GameActivity.Driver d = GameActivity.chooseDriver(this, false);
            if (d.handle != 0) {
                out.append("\n== ").append(d.name).append(" (the driver the game takes)\n").append(report(d.handle, d.name));
            }
            out.append("\nThe game takes: ").append(d.said).append('\n');
            // (The launcher runs the check again when Settings names another by now: launcher/model/facts.cpp,
            // gpu_report_current.)
            out.append("Vulkan driver in Settings: ").append(d.setting).append('\n');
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
    }
}
