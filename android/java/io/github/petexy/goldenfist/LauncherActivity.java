package io.github.petexy.goldenfist;

import android.Manifest;
import android.app.ActivityManager;
import android.content.ClipData;
import android.content.ComponentName;
import android.content.Intent;
import android.content.ServiceConnection;
import android.content.pm.PackageManager;
import android.database.Cursor;
import android.net.Uri;
import android.os.Build;
import android.os.Bundle;
import android.os.Handler;
import android.os.IBinder;
import android.os.Looper;
import android.provider.OpenableColumns;
import android.system.Os;
import android.util.Log;
import android.view.KeyEvent;
import android.widget.Toast;

import org.libsdl.app.SDLActivity;
import org.libsdl.app.SDLControllerManager;

import java.io.File;
import java.io.FileInputStream;
import java.io.FileOutputStream;
import java.io.IOException;
import java.io.InputStream;
import java.io.OutputStream;

/**
 * The launcher: the PC's own Golden Fist Launcher (launcher/ in the repository, the same screens, look, texts and
 * sounds) as SDL's activity around libttt2launcher.so. This class is only what Android needs of Java: the app's
 * folders handed to the launcher before it starts, and the methods the launcher calls (JNI, from
 * launcher/app/backend_android.cpp) for what only Java can do: the document picker's grants, the build's process,
 * the game's activity, the GPU check, the share sheet, going to the background.
 */
public class LauncherActivity extends SDLActivity {
    private static final String TAG = "GoldenFist";

    @Override
    protected void onCreate(Bundle savedInstanceState) {
        prepare();
        super.onCreate(savedInstanceState);
    }

    /** The launcher's environment, before SDL loads it: Linux's variables, pointed into the app's own storage. */
    private void prepare() {
        try {
            final File home = Storage.home(this), logs = Storage.logs(this);
            for (File f : new File[] {home, new File(home, "config"), new File(home, "data"), logs}) f.mkdirs();
            Os.setenv("HOME", home.getAbsolutePath(), true);
            Os.setenv("XDG_CONFIG_HOME", new File(home, "config").getAbsolutePath(), true);
            Os.setenv("XDG_DATA_HOME", new File(home, "data").getAbsolutePath(), true);
            Os.setenv("XDG_CACHE_HOME", getCacheDir().getAbsolutePath(), true);
            // The launcher's "System" language is the phone's: its list as gettext's LANGUAGE ("pl_PL:en_US"; an
            // app's process has no LANG), which the launcher reads as on Linux.
            final android.os.LocaleList locales = getResources().getConfiguration().getLocales();
            final StringBuilder list = new StringBuilder();
            for (int i = 0; i < locales.size(); ++i) {
                final java.util.Locale l = locales.get(i);
                if (l.getLanguage().isEmpty()) continue;
                if (list.length() > 0) list.append(':');
                list.append(l.getLanguage());
                if (!l.getCountry().isEmpty()) list.append('_').append(l.getCountry());
            }
            Os.setenv("LANGUAGE", list.toString(), true);
            Os.setenv("TTT2_ANDROID_FILES", getFilesDir().getAbsolutePath(), true);
            Os.setenv("TTT2_ANDROID_TOOLS", getApplicationInfo().nativeLibraryDir, true);
            Os.setenv("TTT2_ANDROID_ABI", Build.SUPPORTED_ABIS[0], true);
            Os.setenv("TTT2_ANDROID_APP_VERSION", Storage.appVersion(this), true);
            Os.setenv("TTT2_ANDROID_APP_INFO", Storage.appInfo(this), true);
            Os.setenv("TTT2_ANDROID_KIT_VERSION", Storage.kitVersion(this), true);
            final Uri game = Storage.game(this);
            Os.setenv("TTT2_ANDROID_GAME", game == null ? "" : game.toString(), true);
            DriverStore.cleanUp(this);
        } catch (Exception e) {
            Log.e(TAG, "the launcher's environment: " + e);
        }
    }

    @Override
    protected String[] getLibraries() {
        return new String[] {"ttt2launcher"}; // (SDL is built into it)
    }

    /**
     * Android's back (the navigation bar's button or gesture) reaches the launcher as the PC's Esc, its Back: sent here
     * as KEYCODE_BACK, which SDL gives as AC_BACK (Android takes the key before SDL's view would see it, so SDL 3.4.18
     * sent nothing by itself), and the launcher's window makes Escape of it without counting it as a keyboard (the
     * prompts stay those of the finger or the controller in use). A controller's buttons stay SDL's.
     */
    @Override
    public boolean dispatchKeyEvent(KeyEvent event) {
        if (event.getKeyCode() == KeyEvent.KEYCODE_BACK && !SDLControllerManager.isDeviceSDLJoystick(event.getDeviceId())) {
            if (event.getAction() == KeyEvent.ACTION_DOWN && event.getRepeatCount() == 0) {
                onNativeKeyDown(KeyEvent.KEYCODE_BACK);
            } else if (event.getAction() == KeyEvent.ACTION_UP) {
                onNativeKeyUp(KeyEvent.KEYCODE_BACK);
            }
            return true;
        }
        return super.dispatchKeyEvent(event);
    }

    @Override
    protected void onResume() {
        super.onResume();
        looker.post(look);
    }

    @Override
    protected void onPause() {
        super.onPause();
        looker.removeCallbacks(look);
    }

    @Override
    protected void onDestroy() {
        unbindShaders();
        super.onDestroy();
        // (The launcher starts once per process, as on a PC; the build and the game have processes of their own.)
        if (isFinishing()) System.exit(0);
    }

    // ---------------------------------------------------------------- called by the launcher (JNI, any thread)

    /** A document's name and size, "NAME\nSIZE", or null when it cannot be read (any more). */
    public String describeDocument(String uri) {
        try (Cursor c = getContentResolver().query(Uri.parse(uri),
                new String[] {OpenableColumns.DISPLAY_NAME, OpenableColumns.SIZE}, null, null, null)) {
            if (c != null && c.moveToFirst()) {
                return c.getString(0) + "\n" + (c.isNull(1) ? 0 : c.getLong(1));
            }
        } catch (Exception e) {
            Log.w(TAG, "describe " + uri + ": " + e);
        }
        return null;
    }

    /** The picker's grant kept for good (the build and the game read the file later, from their own processes). */
    public boolean keepDocument(String uri, String what) {
        try {
            getContentResolver().takePersistableUriPermission(Uri.parse(uri), Intent.FLAG_GRANT_READ_URI_PERMISSION);
        } catch (SecurityException e) {
            Log.w(TAG, "no lasting grant for " + uri + ": " + e);
            return false;
        }
        if (what.equals("game")) Storage.settings(this).edit().putString("game", uri).apply();
        Log.i(TAG, "kept " + what + ": " + uri);
        return true;
    }

    public boolean gameRunning() {
        return pidOf(":game") > 0;
    }

    public boolean buildRunning() {
        return pidOf(":build") > 0;
    }

    /** The game's activity; texts: its own in the launcher's language (Texts). */
    public boolean startGame(String[] texts) {
        try {
            startActivity(new Intent(this, GameActivity.class).putExtra("texts", texts));
            return true;
        } catch (Exception e) {
            Log.e(TAG, "the game's activity: " + e);
            return false;
        }
    }

    /**
     * The game started again after a custom driver ended its start (the launcher set Vulkan driver back to Automatic
     * first): `message` says so over the game.
     */
    public boolean restartGame(String[] texts, String message) {
        try {
            startActivity(new Intent(this, GameActivity.class).putExtra("texts", texts).putExtra("message", message));
            return true;
        } catch (Exception e) {
            Log.e(TAG, "the game's activity: " + e);
            return false;
        }
    }

    public void stopGame() {
        final int pid = pidOf(":game");
        if (pid > 0) android.os.Process.killProcess(pid);
    }

    /**
     * The build of the game program, in the ":build" process; its log and end are files the launcher follows. texts:
     * its notification's and error lines' texts in the launcher's language (Texts).
     */
    public boolean startBuild(String game, boolean resume, String[] texts) {
        if (Build.VERSION.SDK_INT >= 33 && checkSelfPermission(Manifest.permission.POST_NOTIFICATIONS)
                != PackageManager.PERMISSION_GRANTED) {
            // (The build's notification: asked once; the build runs either way.)
            runOnUiThread(() -> requestPermissions(new String[] {Manifest.permission.POST_NOTIFICATIONS}, 1));
        }
        if (pidOf(":build") <= 0) {
            Storage.buildLog(this).delete();
            Storage.buildStatus(this).delete();
        }
        try {
            final Intent start = new Intent(this, BuildService.class).putExtra("game", game).putExtra("resume", resume)
                    .putExtra("texts", texts);
            startForegroundService(start);
            return true;
        } catch (Exception e) {
            Log.e(TAG, "the build's service: " + e);
            return false;
        }
    }

    public void stopBuild() {
        try {
            startService(new Intent(this, BuildService.class).setAction(BuildService.STOP));
        } catch (Exception e) {
            Log.e(TAG, "stopping the build: " + e);
        }
    }

    /** A document opened for reading in this process: its descriptor (the caller closes it), -1 when it cannot be. */
    public int openDocument(String uri) {
        try {
            final android.os.ParcelFileDescriptor f = getContentResolver().openFileDescriptor(Uri.parse(uri), "r");
            return f == null ? -1 : f.detachFd();
        } catch (Exception e) {
            Log.w(TAG, "open " + uri + ": " + e);
            return -1;
        }
    }

    public boolean fightersRunning() {
        return pidOf(":fighters") > 0;
    }

    /**
     * The importer in the ":fighters" process (FightersService): args are its arguments, with "@file" and "@game" in
     * place of the documents `file` and `game`, which that process opens; its log and end are files the launcher
     * follows. language: the importer's (its own lines); texts: the service's (Texts), both the launcher's.
     */
    public boolean startFighters(String[] args, String file, String game, String language, String[] texts) {
        if (Build.VERSION.SDK_INT >= 33 && checkSelfPermission(Manifest.permission.POST_NOTIFICATIONS)
                != PackageManager.PERMISSION_GRANTED) {
            runOnUiThread(() -> requestPermissions(new String[] {Manifest.permission.POST_NOTIFICATIONS}, 1));
        }
        if (pidOf(":fighters") > 0) return false; // (one at a time)
        Storage.fightersLog(this).delete();
        Storage.fightersStatus(this).delete();
        try {
            final Intent start = new Intent(this, FightersService.class).putExtra("args", args)
                    .putExtra("file", file).putExtra("game", game).putExtra("language", language)
                    .putExtra("texts", texts);
            startForegroundService(start);
            return true;
        } catch (Exception e) {
            Log.e(TAG, "the importer's service: " + e);
            return false;
        }
    }

    public void stopFighters() {
        try {
            startService(new Intent(this, FightersService.class).setAction(FightersService.STOP));
        } catch (Exception e) {
            Log.e(TAG, "stopping the importer: " + e);
        }
    }

    public boolean shadersRunning() {
        return pidOf(":shaders") > 0;
    }

    /** "Prepare shaders before playing" in the ":shaders" process (ShadersService); its log and end are files. */
    public boolean startShaders() {
        if (pidOf(":shaders") > 0) return true; // (the one that runs is followed)
        Storage.shadersLog(this).delete();
        Storage.shadersStatus(this).delete();
        try {
            startService(new Intent(this, ShadersService.class));
        } catch (Exception e) {
            Log.e(TAG, "the shaders' service: " + e);
            return false;
        }
        bindShaders();
        return true;
    }

    // A started service's process is put in the system's background groups: on a Snapdragon 732G two of its slow
    // cores (cpuset "background": 4-5), where the shaders took 73 s (407 pipelines on 7 threads, all waiting for those
    // two cores). Bound by the activity in front with BIND_IMPORTANT, it runs as the launcher does, on all the cores,
    // while the launcher is in front; started as well, it goes on (slower) when the player leaves.
    private ServiceConnection shadersBinding;

    private synchronized void bindShaders() {
        unbindShaders();
        final ServiceConnection binding = new ServiceConnection() {
            @Override
            public void onServiceConnected(ComponentName name, IBinder service) {}

            @Override
            public void onServiceDisconnected(ComponentName name) {
                unbindShaders(this); // (its process ended: done or stopped)
            }
        };
        try {
            if (bindService(new Intent(this, ShadersService.class), binding, BIND_IMPORTANT)) shadersBinding = binding;
            else unbindService(binding);
        } catch (Exception e) {
            Log.w(TAG, "shaders: not bound (it runs in the background): " + e);
        }
    }

    private synchronized void unbindShaders() {
        unbindShaders(shadersBinding);
    }

    private synchronized void unbindShaders(ServiceConnection binding) {
        if (binding == null || binding != shadersBinding) return;
        try {
            unbindService(binding);
        } catch (Exception e) {
            Log.w(TAG, "shaders: " + e);
        }
        shadersBinding = null;
    }

    /** Stopped (the launcher's Stop): its process ends; the shaders it made so far stay in the caches. */
    public void stopShaders() {
        final int pid = pidOf(":shaders");
        if (pid <= 0) return;
        try (java.io.FileOutputStream f = new java.io.FileOutputStream(Storage.shadersStatus(this))) {
            f.write("exit 143".getBytes(java.nio.charset.StandardCharsets.UTF_8));
        } catch (Exception e) {
            Log.w(TAG, "shaders: no status: " + e);
        }
        android.os.Process.killProcess(pid);
        unbindShaders();
    }

    /**
     * A Vulkan driver from the system's picker (`uri`, named `name` by its provider) copied into the app and checked
     * in the ":check" process, on a thread of its own: DriverStore.install (files/drivers/install.txt says how it
     * goes). False while another is being installed.
     */
    public boolean installDriver(String uri, String name) {
        if (DriverStore.installing()) return false;
        final Uri u = Uri.parse(uri);
        new Thread(() -> DriverStore.install(this, u, name), "driver-install").start();
        return true;
    }

    public boolean driverInstalling() {
        return DriverStore.installing();
    }

    /** The GPU check in its own process: it writes files/logs/gpu-check.txt, which the launcher shows. */
    public void startGpuCheck() {
        try {
            startService(new Intent(this, GpuCheckService.class));
        } catch (Exception e) {
            Log.e(TAG, "the GPU check: " + e);
        }
    }

    /** A log of the app's (files/logs) through the system's share sheet. */
    public boolean shareFile(String path) {
        final File file = new File(path);
        if (!file.isFile()) return false;
        final Uri uri = FileShareProvider.uri(file);
        final Intent send = new Intent(Intent.ACTION_SEND);
        send.setType("text/plain");
        send.putExtra(Intent.EXTRA_SUBJECT, getString(R.string.app_name) + ": " + file.getName());
        send.putExtra(Intent.EXTRA_STREAM, uri);
        send.setClipData(ClipData.newRawUri(file.getName(), uri));
        send.addFlags(Intent.FLAG_GRANT_READ_URI_PERMISSION);
        try {
            startActivity(Intent.createChooser(send, file.getName()));
            return true;
        } catch (Exception e) {
            Log.e(TAG, "share: " + e);
            return false;
        }
    }

    /** Back on the launcher's first screen: the app goes to the background, as any app's back does. */
    public void leaveApp() {
        runOnUiThread(() -> moveTaskToBack(true));
    }

    private int pidOf(String suffix) {
        final ActivityManager am = (ActivityManager) getSystemService(ACTIVITY_SERVICE);
        if (am.getRunningAppProcesses() == null) return -1;
        for (ActivityManager.RunningAppProcessInfo p : am.getRunningAppProcesses()) {
            if (p.processName.equals(getPackageName() + suffix)) return p.pid;
        }
        return -1;
    }

    // ---------------------------------------------------------------- a game program built on a PC (tests)

    /**
     * A test route only (the app builds the game itself): a game program a PC put into the app's folder on the
     * shared storage, where adb may write without root or run-as (`adb push libttt2.so
     * /sdcard/Android/data/PACKAGE/files/`), is taken in once it is whole and for this processor, then removed there.
     */
    private final Handler looker = new Handler(Looper.getMainLooper());
    private final Runnable look = new Runnable() {
        @Override
        public void run() {
            takeDroppedProgram();
            looker.postDelayed(this, 2000);
        }
    };
    private long droppedSize = -1, droppedTime = -1;
    private boolean importing;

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
        importing = true;
        Log.i(TAG, "a game program in " + dropped + ": taking it in");
        new Thread(() -> {
            String said;
            try {
                said = String.format("Imported (%.0f MB)", Storage.importProgram(this, dropped) / 1e6);
            } catch (Exception e) {
                said = "Not imported: " + e.getMessage();
            }
            if (!dropped.delete()) Log.w(TAG, "cannot remove " + dropped);
            final String shown = said;
            Log.i(TAG, "import: " + shown);
            runOnUiThread(() -> {
                importing = false;
                Toast.makeText(this, shown, Toast.LENGTH_LONG).show();
            });
        }, "import").start();
    }
}
