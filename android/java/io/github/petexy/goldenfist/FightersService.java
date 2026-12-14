package io.github.petexy.goldenfist;

import android.app.Notification;
import android.app.NotificationChannel;
import android.app.NotificationManager;
import android.app.PendingIntent;
import android.app.Service;
import android.content.Intent;
import android.content.pm.ServiceInfo;
import android.net.Uri;
import android.os.Build;
import android.os.IBinder;
import android.os.ParcelFileDescriptor;
import android.os.PowerManager;
import android.util.Log;

import java.io.BufferedReader;
import java.io.FileOutputStream;
import java.io.IOException;
import java.io.InputStream;
import java.io.InputStreamReader;
import java.io.OutputStream;
import java.nio.charset.StandardCharsets;
import java.util.ArrayList;
import java.util.List;

/**
 * The fighters' importer (the launcher's C++ import, libttt2-fighters.so from the native library folder) in the app's
 * ":fighters" process: a file of fighters imported, fighters removed, or what they share made again. As the build's
 * service: a foreground service with a notification and a wake lock, so that an import of minutes (and up to 2.7 GB
 * of memory for 24 fighters) goes on while the screen is off or the launcher is closed, and Android ends it last when
 * memory runs short; a process of its own, so that if Android ends it all the same only it ends, and the launcher
 * says so. Its output goes to files/logs/fighters.log and its end to fighters.status ("running", then "exit N"),
 * which the launcher follows. The importer never leaves half a pack: a stopped or ended run is simply run again.
 *
 * The launcher gives the arguments with two words in place of files only this process may open: "@file" (the
 * .fighters document) and "@game" (the player's .wua), each opened here from its URI and inherited as
 * /proc/self/fd/N. Its texts are the launcher's, in its language (Texts: handed over with the start).
 */
public class FightersService extends Service {
    private static final String TAG = "GoldenFist";
    static final String STOP = "io.github.petexy.goldenfist.STOP_FIGHTERS";
    private static final String CHANNEL = "fighters";
    private static final int NOTE = 2;

    static {
        System.loadLibrary("ttt2spawn");
    }
    /** posix_spawn of argv with envp, the descriptors of `keep` inherited; fds[0]: the read end of its output. */
    private static native int spawn(String[] argv, String[] envp, int[] keep, int[] fds);
    private static native int waitFor(int pid);
    private static native void signal(int pid, int signal);

    private volatile int child = -1;
    private volatile boolean stopping;
    private Thread worker;
    private PowerManager.WakeLock wake;
    private Notification.Builder note;
    private Texts texts = new Texts(null);

    @Override
    public IBinder onBind(Intent intent) {
        return null;
    }

    @Override
    public int onStartCommand(Intent intent, int flags, int startId) {
        if (intent != null && STOP.equals(intent.getAction())) {
            stop("stopped by the player");
            if (worker == null) stopSelf();
            return START_NOT_STICKY;
        }
        if (worker != null) return START_NOT_STICKY; // (one at a time: the launcher follows the one that runs)
        final String[] args = intent == null ? null : intent.getStringArrayExtra("args");
        final String file = intent == null ? null : intent.getStringExtra("file");
        final String game = intent == null ? null : intent.getStringExtra("game");
        final String language = intent == null ? null : intent.getStringExtra("language");
        texts = Texts.of(intent);
        final String verb = args == null || args.length == 0 ? "" : args[0];
        foreground(verb.equals("remove") ? texts.get("android.note_removing", "Removing fighters")
                 : verb.equals("only-shared") ? texts.get("step.shared", "Updating what the added characters share")
                 : texts.get("android.note_importing", "Importing fighters"));
        wake = ((PowerManager) getSystemService(POWER_SERVICE)).newWakeLock(PowerManager.PARTIAL_WAKE_LOCK,
                "goldenfist:fighters");
        wake.acquire(2 * 3600 * 1000L);
        worker = new Thread(() -> work(args, file, game, language), "fighters");
        worker.start();
        return START_NOT_STICKY;
    }

    @Override
    public void onTimeout(int startId, int fgsType) {
        stop("Android's time limit for the importer's service");
    }

    private void stop(String why) {
        stopping = true;
        final int pid = child;
        Log.i(TAG, "fighters: stopping (" + why + ")");
        if (pid > 0) signal(pid, 15); // (the importer stops between pieces, leaves no half pack, ends with 143)
    }

    private void foreground(String title) {
        final NotificationManager nm = getSystemService(NotificationManager.class);
        // (its name in Android's settings of the app's notifications: in the language of the run that made it last)
        nm.createNotificationChannel(new NotificationChannel(CHANNEL,
                texts.get("android.note_fighters_channel", "Fighters"), NotificationManager.IMPORTANCE_LOW));
        final PendingIntent open = PendingIntent.getActivity(this, 0, new Intent(this, LauncherActivity.class),
                PendingIntent.FLAG_IMMUTABLE | PendingIntent.FLAG_UPDATE_CURRENT);
        note = new Notification.Builder(this, CHANNEL)
                .setSmallIcon(android.R.drawable.stat_sys_download)
                .setContentTitle(title)
                .setContentText(texts.get("android.note_starting", "Starting"))
                .setContentIntent(open)
                .setOngoing(true)
                .setOnlyAlertOnce(true)
                .setProgress(0, 0, true);
        if (Build.VERSION.SDK_INT >= 34) {
            startForeground(NOTE, note.build(), ServiceInfo.FOREGROUND_SERVICE_TYPE_DATA_SYNC);
        } else {
            startForeground(NOTE, note.build());
        }
    }

    private void progress(String text, int done, int total) {
        if (text != null) note.setContentText(text);
        note.setProgress(total, done, total <= 0);
        getSystemService(NotificationManager.class).notify(NOTE, note.build());
    }

    private void status(String text) {
        try (OutputStream out = new FileOutputStream(Storage.fightersStatus(this))) {
            out.write((text + "\n").getBytes(StandardCharsets.UTF_8));
        } catch (IOException e) {
            Log.e(TAG, "fighters: status: " + e);
        }
    }

    private void work(String[] args, String file, String game, String language) {
        int code = 1;
        try (OutputStream log = new FileOutputStream(Storage.fightersLog(this), true)) {
            status("running");
            final java.util.function.Consumer<String> say = line -> {
                try {
                    log.write((line + "\n").getBytes(StandardCharsets.UTF_8));
                    log.flush();
                } catch (IOException e) {
                    Log.e(TAG, "fighters: log: " + e);
                }
            };
            code = run(args, file, game, language, say);
        } catch (Exception e) {
            Log.e(TAG, "fighters: " + e);
        }
        Log.i(TAG, "fighters: ended (" + code + ")");
        status("exit " + code);
        if (wake != null && wake.isHeld()) wake.release();
        stopForeground(STOP_FOREGROUND_REMOVE);
        stopSelf();
        // (The process ends with the run: the launcher sees it gone; the next one starts afresh, its memory freed.)
        System.exit(0);
    }

    /** A document opened for reading, as a descriptor this process keeps (-1: it cannot be opened). */
    private int open(String uri) {
        try {
            final ParcelFileDescriptor f = getContentResolver().openFileDescriptor(Uri.parse(uri), "r");
            return f == null ? -1 : f.detachFd();
        } catch (Exception e) {
            Log.w(TAG, "fighters: open " + uri + ": " + e);
            return -1;
        }
    }

    private int run(String[] args, String file, String game, String language,
                    java.util.function.Consumer<String> say) throws Exception {
        if (args == null || args.length == 0) {
            say.accept("@error nothing to do");
            return 1;
        }
        final List<Integer> kept = new ArrayList<>();
        final String tools = getApplicationInfo().nativeLibraryDir;
        final String[] argv = new String[args.length + 1];
        argv[0] = tools + "/libttt2-fighters.so";
        for (int i = 0; i < args.length; ++i) {
            String a = args[i];
            if (a.equals("@file") || a.equals("@game")) {
                final boolean isFile = a.equals("@file");
                final int fd = open(isFile ? file : game);
                if (fd < 0) {
                    say.accept("@error " + (isFile
                            ? texts.get("app.android_file_gone", "The file cannot be opened any more: choose it again.")
                            : texts.get("check.android_game_gone",
                                        "The chosen .wua cannot be opened any more: choose it again.")));
                    for (int k : kept) ParcelFileDescriptor.adoptFd(k).close();
                    return 1;
                }
                kept.add(fd);
                a = "/proc/self/fd/" + fd;
            }
            argv[i + 1] = a;
        }
        final java.io.File home = Storage.home(this);
        final List<String> env = new ArrayList<>(List.of("HOME=" + home,
                "XDG_CONFIG_HOME=" + new java.io.File(home, "config"), "XDG_DATA_HOME=" + new java.io.File(home, "data"),
                "XDG_CACHE_HOME=" + getCacheDir(), "TMPDIR=" + getCacheDir(), "PATH=/system/bin", "LANG=C.UTF-8"));
        if (language != null && !language.isEmpty()) env.add("TTT2_TEXT_LANGUAGE=" + language);
        final int[] keep = new int[kept.size()];
        for (int i = 0; i < keep.length; ++i) keep[i] = kept.get(i);
        say.accept("ttt2-fighters: " + String.join(" ", argv));
        final int[] fds = new int[1];
        final int pid = spawn(argv, env.toArray(new String[0]), keep, fds);
        if (pid <= 0) {
            say.accept("@error " + texts.get("android.fighters_not_started", "The importer did not start ({code}).",
                                             "code", Integer.toString(-pid)));
            for (int k : keep) ParcelFileDescriptor.adoptFd(k).close();
            return 1;
        }
        child = pid;
        if (stopping) signal(pid, 15);
        try (InputStream out = new ParcelFileDescriptor.AutoCloseInputStream(ParcelFileDescriptor.adoptFd(fds[0]));
             BufferedReader lines = new BufferedReader(new InputStreamReader(out, StandardCharsets.UTF_8))) {
            String step = null;
            for (String line; (line = lines.readLine()) != null;) {
                say.accept(line);
                if (line.startsWith("@step ")) {
                    // ("fighter NAME I N": the fighter's name, I of N; "shared": what all added fighters share)
                    final String[] w = line.substring(6).split(" ");
                    step = w[0].equals("fighter") && w.length >= 4
                         ? texts.get("android.note_fighter", "{name} · {i} of {n}", "name",
                                     texts.get("name." + w[1], w[1]), "i", w[2], "n", w[3])
                         : w[0].equals("shared") ? texts.get("step.shared", "Updating what the added characters share")
                         : w[0];
                    progress(step, 0, 0);
                } else if (line.startsWith("@progress ")) {
                    final String[] p = line.split(" ");
                    try {
                        if (p.length >= 3) progress(step, (int) Math.min(Integer.MAX_VALUE, Long.parseLong(p[1])),
                                                    (int) Math.min(Integer.MAX_VALUE, Long.parseLong(p[2])));
                    } catch (NumberFormatException e) {
                        // (a line the launcher reads, not this notification)
                    }
                }
            }
        }
        final int code = waitFor(pid);
        child = -1;
        for (int k : keep) {
            try {
                ParcelFileDescriptor.adoptFd(k).close();
            } catch (IOException e) {
                // (closed with the process anyway)
            }
        }
        return code;
    }
}
