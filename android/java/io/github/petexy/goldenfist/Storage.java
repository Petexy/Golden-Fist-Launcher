package io.github.petexy.goldenfist;

import android.content.Context;
import android.content.SharedPreferences;
import android.net.Uri;
import android.os.Build;

import java.io.File;
import java.io.FileInputStream;
import java.io.IOException;
import java.io.InputStream;
import java.io.OutputStream;
import java.nio.charset.StandardCharsets;

/** Where the app keeps things: all in its own storage, nothing outside it. */
final class Storage {
    private Storage() {}

    /** The game the player built (on a PC for now, on the phone later): loaded by the game's process. */
    static File library(Context c) { return new File(new File(c.getFilesDir(), "game"), "libttt2.so"); }
    /** The game's HOME: settings (XDG_CONFIG_HOME), saves and added fighters (XDG_DATA_HOME). */
    static File home(Context c) { return new File(c.getFilesDir(), "home"); }
    static File logs(Context c) { return new File(c.getFilesDir(), "logs"); }
    static File gameLog(Context c) { return new File(logs(c), "game.log"); }
    static File previousLog(Context c) { return new File(logs(c), "game-previous.log"); }
    /** Made when the player leaves the game (back twice), removed when it starts: the run ended as it should. */
    static File leftMark(Context c) { return new File(logs(c), "game-left"); }
    static File gpuReport(Context c) { return new File(logs(c), "gpu-check.txt"); }
    /** KEY=VALUE lines put into the game's environment (tests); none by default. */
    static File extraEnvironment(Context c) { return new File(c.getFilesDir(), "env.txt"); }

    static SharedPreferences settings(Context c) {
        return c.getSharedPreferences("launcher", Context.MODE_PRIVATE);
    }
    /** The .wua the player chose (a document URI the app may read for good), or null. */
    static Uri game(Context c) {
        final String s = settings(c).getString("game", null);
        return s == null ? null : Uri.parse(s);
    }

    static String appInfo(Context c) {
        String version = "?";
        try {
            version = c.getPackageManager().getPackageInfo(c.getPackageName(), 0).versionName;
        } catch (Exception e) {
            // (the app's own package: always there)
        }
        return "app " + version + ", " + Build.MANUFACTURER + " " + Build.MODEL + ", Android " + Build.VERSION.RELEASE +
               " (API " + Build.VERSION.SDK_INT + "), " + Build.SUPPORTED_ABIS[0];
    }

    static String read(File f, int maxBytes) {
        try (InputStream in = new FileInputStream(f)) {
            final long size = f.length();
            if (size > maxBytes) in.skip(size - maxBytes);
            final byte[] data = new byte[(int) Math.min(size, maxBytes)];
            int n = 0;
            while (n < data.length) {
                final int r = in.read(data, n, data.length - n);
                if (r < 0) break;
                n += r;
            }
            return new String(data, 0, n, StandardCharsets.UTF_8);
        } catch (IOException e) {
            return null;
        }
    }

    static long copy(InputStream in, OutputStream out) throws IOException {
        final byte[] buffer = new byte[1 << 16];
        long total = 0;
        for (int n; (n = in.read(buffer)) > 0;) {
            out.write(buffer, 0, n);
            total += n;
        }
        return total;
    }
}
