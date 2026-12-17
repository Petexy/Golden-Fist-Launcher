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
    /** The build's output (the launcher follows it) and its state: "running", then "exit N". */
    static File buildLog(Context c) { return new File(logs(c), "build.log"); }
    static File buildStatus(Context c) { return new File(logs(c), "build.status"); }
    /** The importer's output (the launcher follows it: an import, a removal, shared/ made again) and its state. */
    static File fightersLog(Context c) { return new File(logs(c), "fighters.log"); }
    static File fightersStatus(Context c) { return new File(logs(c), "fighters.status"); }
    /** "Prepare shaders before playing" (ShadersService): its output and its state, which the launcher follows. */
    static File shadersLog(Context c) { return new File(logs(c), "shaders.log"); }
    static File shadersStatus(Context c) { return new File(logs(c), "shaders.status"); }
    /** ttt2-build's work folder (kept until the build is done: a stopped build goes on from it). */
    static File buildWork(Context c) { return new File(c.getFilesDir(), "build"); }
    /** The kit the device builds the game with, unpacked from the app's assets (kit/ABI.zip) once per version. */
    static File kit(Context c) { return new File(c.getFilesDir(), "kit"); }
    /** The app's own settings (written by the launcher): vulkan_driver = auto | system | custom:ID. */
    static File appSettings(Context c) { return new File(new File(new File(home(c), "config"), "ttt2"), "android.ini"); }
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

    static String appVersion(Context c) {
        try {
            return c.getPackageManager().getPackageInfo(c.getPackageName(), 0).versionName;
        } catch (Exception e) {
            return "?"; // (the app's own package: always there)
        }
    }

    static String appInfo(Context c) {
        return "app " + appVersion(c) + ", " + Build.MANUFACTURER + " " + Build.MODEL + ", Android " +
               Build.VERSION.RELEASE + " (API " + Build.VERSION.SDK_INT + "), " + Build.SUPPORTED_ABIS[0];
    }

    /** The version of the kit in the app's assets for this device's ABI ("" when the app has none). */
    static String kitVersion(Context c) {
        try (InputStream in = c.getAssets().open("kit/" + Build.SUPPORTED_ABIS[0] + ".version")) {
            final byte[] data = new byte[256];
            final int n = in.read(data);
            return n <= 0 ? "" : new String(data, 0, n, StandardCharsets.UTF_8).trim();
        } catch (IOException e) {
            return "";
        }
    }

    /** One setting of the app's own (android.ini), or `otherwise`. */
    static String appSetting(Context c, String key, String otherwise) {
        final String text = read(appSettings(c), 4096);
        if (text == null) return otherwise;
        for (String line : text.split("\n")) {
            final int eq = line.indexOf('=');
            if (eq > 0 && !line.startsWith("#") && line.substring(0, eq).trim().equals(key)) {
                return line.substring(eq + 1).trim();
            }
        }
        return otherwise;
    }

    /** One setting of the app's own changed (a custom driver that did not start: back to Automatic). */
    static void setAppSetting(Context c, String key, String value) {
        final String text = read(appSettings(c), 4096);
        final StringBuilder out = new StringBuilder();
        boolean set = false;
        for (String line : (text == null ? "" : text).split("\n")) {
            if (line.isEmpty()) continue;
            final int eq = line.indexOf('=');
            if (eq > 0 && !line.startsWith("#") && line.substring(0, eq).trim().equals(key)) {
                if (!set) out.append(key).append(" = ").append(value).append('\n');
                set = true;
            } else {
                out.append(line).append('\n');
            }
        }
        if (!set) out.append(key).append(" = ").append(value).append('\n');
        try {
            final File f = appSettings(c), part = new File(f.getPath() + ".part");
            f.getParentFile().mkdirs();
            try (OutputStream o = new java.io.FileOutputStream(part)) {
                o.write(out.toString().getBytes(StandardCharsets.UTF_8));
            }
            if (!part.renameTo(f)) throw new IOException("not put in place");
        } catch (IOException e) {
            android.util.Log.w("GoldenFist", "settings: " + key + " not written: " + e);
        }
    }

    /**
     * A game program from elsewhere (tests: one built on a PC) into the app's storage, if it is one for this
     * device's processor and whole; its record says the app's kit version (the launcher then sees it installed).
     * Returns its size.
     */
    static long importProgram(Context c, File from) throws Exception {
        final File lib = library(c), part = new File(lib.getParentFile(), "libttt2.so.part");
        try {
            lib.getParentFile().mkdirs();
            long size;
            try (InputStream in = new FileInputStream(from); OutputStream out = new java.io.FileOutputStream(part)) {
                size = copy(in, out);
            }
            // Its ELF header (64-bit, little-endian): a shared object for this processor, and whole: the section
            // table, which the linker writes last, ends within the file (a copy cut short does not).
            final java.nio.ByteBuffer head = java.nio.ByteBuffer.allocate(64).order(java.nio.ByteOrder.LITTLE_ENDIAN);
            try (InputStream in = new FileInputStream(part)) {
                if (in.read(head.array()) != 64) throw new IllegalArgumentException("too short");
            }
            final boolean arm = Build.SUPPORTED_ABIS[0].equals("arm64-v8a");
            if (head.getInt(0) != 0x464C457F || head.get(4) != 2 || head.get(5) != 1 || head.getShort(16) != 3) {
                throw new IllegalArgumentException("not a shared object (libttt2.so)");
            }
            if (head.getShort(18) != (arm ? 183 : 62)) {
                throw new IllegalArgumentException("built for another processor than this device's " + Build.SUPPORTED_ABIS[0]);
            }
            final long end = head.getLong(0x28) + (long) (head.getShort(0x3C) & 0xFFFF) * (head.getShort(0x3A) & 0xFFFF);
            if (end > size) {
                throw new IllegalArgumentException(String.format("incomplete (%.0f of %.0f MB)", size / 1e6, end / 1e6));
            }
            if (lib.exists() && !lib.delete()) throw new IllegalStateException("the old one cannot be replaced");
            if (!part.renameTo(lib)) throw new IllegalStateException("cannot be put in place");
            lib.setReadOnly();
            try (OutputStream out = new java.io.FileOutputStream(new File(lib.getParentFile(), ".ttt2-build"))) {
                out.write(("kit " + kitVersion(c) + "\ncompiler imported\n").getBytes(StandardCharsets.UTF_8));
            }
            return size;
        } finally {
            part.delete();
        }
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
