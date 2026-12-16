package io.github.petexy.goldenfist;

import android.app.ActivityManager;
import android.app.Application;
import android.content.Context;
import android.content.Intent;
import android.net.Uri;
import android.os.Build;
import android.util.Log;

import org.json.JSONObject;

import java.io.BufferedInputStream;
import java.io.ByteArrayOutputStream;
import java.io.File;
import java.io.FileInputStream;
import java.io.FileOutputStream;
import java.io.IOException;
import java.io.InputStream;
import java.io.OutputStream;
import java.nio.ByteBuffer;
import java.nio.ByteOrder;
import java.nio.charset.StandardCharsets;
import java.security.MessageDigest;
import java.util.LinkedHashMap;
import java.util.Locale;
import java.util.Map;
import java.util.zip.ZipEntry;
import java.util.zip.ZipInputStream;

/**
 * Vulkan drivers the player installs (Settings > Launcher > Install a driver...): a newer Turnip than the app's, or any
 * driver made for libadrenotools. Two forms are taken: the package emulators use (a .zip with the driver's .so files and
 * a meta.json: schemaVersion, name, description, author, packageVersion, vendor, driverVersion, minApi, libraryName),
 * or a driver's .so on its own. Each goes into files/drivers/ID (ID: the start of its library's SHA-256), its .so files
 * read-only, with driver.txt (what the launcher shows: its name and version, and what the check found) beside them.
 * <p>
 * A driver is someone else's code the player chose to run: it is tried in the ":check" process before it can be chosen
 * (GpuCheckService: it must be the library that answers, show a device, make one, and offer what the game needs; a
 * crash there ends only that process, and the package is refused), and again each time the game starts
 * (GameActivity.chooseDriver), as the game makes its device. When it fails then, the game takes Automatic, Vulkan
 * driver is set back to Automatic, and files/drivers/fallback.txt says why (the launcher shows it).
 */
final class DriverStore {
    private static final String TAG = "GoldenFist";

    private DriverStore() {}

    static File root(Context c) { return new File(c.getFilesDir(), "drivers"); }
    static File folder(Context c, String id) { return new File(root(c), id); }
    static File info(Context c, String id) { return new File(folder(c, id), "driver.txt"); }
    /** The last install: state copying | checking | ok | refused, the file's name, the driver's id, why. */
    static File installState(Context c) { return new File(root(c), "install.txt"); }
    /** The last start that fell back to Automatic: the driver's name, why, when. */
    static File fallbackNote(Context c) { return new File(root(c), "fallback.txt"); }
    /** Made while a start tries a custom driver: a process that dies in the try leaves it ("ID PROCESS"). */
    static File tryingMark(Context c) { return new File(Storage.logs(c), "driver-trying"); }
    /** The game's start: "custom:ID NAME" when it took a custom driver (the launcher reads it when the game ends). */
    static File takenMark(Context c) { return new File(Storage.logs(c), "driver-taken"); }

    // libttt2driver.so (runtime/src/android/driver.cpp): the driver opened through libadrenotools and tried at `level`
    // (1: a device listed and made; 2: the game's device). "ok\tDEVICE\tVULKAN\tNAME\tINFO\tVERSION\tID" or "fail\tWHY".
    private static native String openCustom(String hooks, String folder, String library, int level, long[] handle);

    /** A refusal of the package, said to the player as it is. */
    static final class Refused extends Exception {
        Refused(String why) {
            super(why);
        }
    }

    // ---------------------------------------------------------------- key = value files

    static Map<String, String> read(File f) {
        final Map<String, String> out = new LinkedHashMap<>();
        final String text = Storage.read(f, 1 << 16);
        if (text == null) return out;
        for (String line : text.split("\n")) {
            final int eq = line.indexOf('=');
            if (eq > 0 && !line.startsWith("#")) out.put(line.substring(0, eq).trim(), line.substring(eq + 1).trim());
        }
        return out;
    }

    static void write(File f, Map<String, String> values) throws IOException {
        final StringBuilder b = new StringBuilder();
        for (Map.Entry<String, String> e : values.entrySet()) {
            b.append(e.getKey()).append(" = ").append(e.getValue() == null ? "" : e.getValue().replaceAll("[\r\n]+", " "))
                    .append('\n');
        }
        f.getParentFile().mkdirs();
        final File part = new File(f.getPath() + ".part");
        try (OutputStream out = new FileOutputStream(part)) {
            out.write(b.toString().getBytes(StandardCharsets.UTF_8));
        }
        if (!part.renameTo(f)) throw new IOException("cannot write " + f);
    }

    private static void writeQuietly(File f, Map<String, String> values) {
        try {
            write(f, values);
        } catch (IOException e) {
            Log.w(TAG, "driver: " + e);
        }
    }

    private static Map<String, String> map(String... pairs) {
        final Map<String, String> out = new LinkedHashMap<>();
        for (int i = 0; i + 1 < pairs.length; i += 2) out.put(pairs[i], pairs[i + 1]);
        return out;
    }

    static void deleteTree(File f) {
        final File[] children = f.listFiles();
        if (children != null)
            for (File child : children) deleteTree(child);
        if (f.exists() && !f.delete()) Log.w(TAG, "driver: cannot remove " + f);
    }

    static int pidOf(Context c, String suffix) {
        final ActivityManager am = (ActivityManager) c.getSystemService(Context.ACTIVITY_SERVICE);
        if (am == null || am.getRunningAppProcesses() == null) return -1;
        for (ActivityManager.RunningAppProcessInfo p : am.getRunningAppProcesses()) {
            if (p.processName.equals(c.getPackageName() + suffix)) return p.pid;
        }
        return -1;
    }

    // ---------------------------------------------------------------- installing

    private static volatile boolean installing;

    static boolean installing() {
        return installing;
    }

    /**
     * The document `uri` (named `shown` by its provider) taken in as a driver and checked; on a thread of the
     * launcher's process (LauncherActivity.installDriver). Its progress and end are in install.txt, which the launcher
     * follows. A refused package leaves nothing behind.
     */
    static void install(Context c, Uri uri, String shown) {
        installing = true;
        final File root = root(c), work = new File(root, ".new");
        String id = "", why = null;
        try {
            root.mkdirs();
            writeQuietly(installState(c), map("state", "copying", "file", shown));
            deleteTree(work);
            if (!work.mkdirs()) throw new IOException("no room for it in the app's files");
            final Map<String, String> info = unpack(c, uri, shown, work);
            id = sha256(new File(work, info.get("library"))).substring(0, 12);
            // (Code is never left where it could still be changed.)
            final File[] files = work.listFiles();
            if (files != null)
                for (File f : files)
                    if (f.getName().endsWith(".so")) f.setReadOnly();
            final File folder = folder(c, id);
            if (folder.exists()) {
                final Map<String, String> was = read(info(c, id));
                if ("ok".equals(was.get("state"))) {
                    throw new Refused("it is installed already, as " + was.get("name"));
                }
                deleteTree(folder);
            }
            info.put("state", "checking");
            write(new File(work, "driver.txt"), info);
            if (!work.renameTo(folder)) throw new IOException("it cannot be put in place");
            writeQuietly(installState(c), map("state", "checking", "file", shown, "id", id));
            Log.i(TAG, "driver: " + shown + " unpacked as " + id + " (" + info.get("library") + "): checking it");
            why = check(c, id);
        } catch (Refused e) {
            why = e.getMessage();
        } catch (Exception e) {
            why = "it could not be read (" + e.getMessage() + ")";
            Log.w(TAG, "driver: " + shown + ": " + e);
        } finally {
            deleteTree(work);
            if (why != null && !id.isEmpty()) deleteTree(folder(c, id));
            writeQuietly(installState(c), why == null ? map("state", "ok", "file", shown, "id", id)
                                                       : map("state", "refused", "file", shown, "why", why));
            Log.i(TAG, "driver: " + shown + (why == null ? ": installed as " + id : ": refused: " + why));
            installing = false;
        }
    }

    /**
     * What an install the app's end cut short left (the launcher's start): its work folder, a driver never checked,
     * and an install.txt that still says it is going on.
     */
    static void cleanUp(Context c) {
        if (installing) return;
        final File[] folders = root(c).listFiles();
        if (folders == null) return;
        for (File f : folders) {
            if (!f.isDirectory()) continue;
            if (f.getName().startsWith(".") || !"ok".equals(read(new File(f, "driver.txt")).get("state"))) {
                Log.i(TAG, "driver: removing what an unfinished install left: " + f.getName());
                deleteTree(f);
            }
        }
        final Map<String, String> state = read(installState(c));
        if ("copying".equals(state.get("state")) || "checking".equals(state.get("state"))) {
            state.put("state", "refused");
            state.put("why", "the app was closed before its check ended");
            state.remove("id");
            writeQuietly(installState(c), state);
        }
    }

    /** The check of driver `id` in the ":check" process, waited for: null when it passed, else why not. */
    private static String check(Context c, String id) {
        try {
            c.startService(new Intent(c, GpuCheckService.class).putExtra("driver", id));
        } catch (Exception e) {
            return "Android did not start the check's process (" + e.getMessage() + ")";
        }
        final long start = System.currentTimeMillis();
        boolean seen = false;
        int gone = 0;
        while (System.currentTimeMillis() - start < 120_000) {
            final Map<String, String> info = read(info(c, id));
            final String state = info.get("state");
            if ("ok".equals(state)) return null;
            if ("refused".equals(state)) return info.get("why");
            final boolean runs = pidOf(c, ":check") > 0;
            seen |= runs;
            gone = runs ? 0 : gone + 1;
            // (Its process gone for two seconds with no answer: the driver ended it. Never seen in 20 s: not started.)
            if (seen && gone >= 8 && !"ok".equals(read(info(c, id)).get("state"))) {
                return "it ended the check's process (the driver crashed)";
            }
            if (!seen && System.currentTimeMillis() - start > 20_000) return "Android did not start the check's process";
            try {
                Thread.sleep(250);
            } catch (InterruptedException e) {
                return "the check was stopped";
            }
        }
        return "the check did not end within two minutes";
    }

    private static final int kMaxFiles = 32;
    private static final long kMaxFile = 128L << 20, kMaxTotal = 256L << 20;

    /** The package's files into `work`; its driver.txt's values. */
    private static Map<String, String> unpack(Context c, Uri uri, String shown, File work) throws Exception {
        final Map<String, String> info = new LinkedHashMap<>();
        try (InputStream raw = c.getContentResolver().openInputStream(uri)) {
            if (raw == null) throw new IOException("the provider gave nothing");
            final BufferedInputStream in = new BufferedInputStream(raw, 1 << 16);
            in.mark(8);
            final byte[] magic = new byte[4];
            final int n = in.read(magic);
            in.reset();
            if (n == 4 && magic[0] == 'P' && magic[1] == 'K' && magic[2] == 3 && magic[3] == 4) {
                unzip(in, shown, work, info);
            } else if (n == 4 && magic[0] == 0x7f && magic[1] == 'E' && magic[2] == 'L' && magic[3] == 'F') {
                String name = shown.matches("[A-Za-z0-9._+-]+\\.so") ? shown : "libvulkan_custom.so";
                try (OutputStream out = new FileOutputStream(new File(work, name))) {
                    copy(in, out, kMaxFile, name);
                }
                info.put("name", shown.toLowerCase(Locale.ROOT).endsWith(".so") ? shown.substring(0, shown.length() - 3) : shown);
                info.put("library", name);
                info.put("kind", "library");
            } else {
                throw new Refused("it is neither a driver package (.zip with meta.json) nor a driver (.so)");
            }
        }
        // Every library a 64-bit ARM shared object, whole (a copy cut short is refused).
        final File[] files = work.listFiles();
        if (files != null)
            for (File f : files)
                if (f.getName().endsWith(".so")) elf(f);
        info.put("file", shown);
        info.put("installed", Long.toString(System.currentTimeMillis()));
        return info;
    }

    private static void unzip(InputStream in, String shown, File work, Map<String, String> info) throws Exception {
        JSONObject meta = null;
        int files = 0;
        long total = 0;
        try (ZipInputStream zip = new ZipInputStream(in)) {
            for (ZipEntry e; (e = zip.getNextEntry()) != null;) {
                if (e.isDirectory()) continue;
                // (Taken by its own name wherever it is in the package: nothing is written outside `work`.)
                final String path = e.getName().replace('\\', '/');
                final String name = path.substring(path.lastIndexOf('/') + 1);
                if (name.isEmpty() || name.startsWith(".")) continue;
                if (name.equalsIgnoreCase("meta.json")) {
                    if (meta != null) throw new Refused("the package has two meta.json files");
                    final ByteArrayOutputStream b = new ByteArrayOutputStream();
                    copy(zip, b, 1 << 16, name);
                    try {
                        meta = new JSONObject(new String(b.toByteArray(), StandardCharsets.UTF_8));
                    } catch (Exception bad) {
                        throw new Refused("its meta.json cannot be read (" + bad.getMessage() + ")");
                    }
                    try (OutputStream out = new FileOutputStream(new File(work, "meta.json"))) {
                        out.write(b.toByteArray());
                    }
                    continue;
                }
                if (!name.endsWith(".so")) continue; // (a readme, a licence: not needed to run it)
                if (!name.matches("[A-Za-z0-9._+-]+")) throw new Refused("a file name in it is not usable: " + name);
                final File out = new File(work, name);
                if (out.exists()) throw new Refused("it has two files named " + name);
                if (++files > kMaxFiles) throw new Refused("it has more than " + kMaxFiles + " libraries");
                try (OutputStream o = new FileOutputStream(out)) {
                    total += copy(zip, o, kMaxFile, name);
                }
                if (total > kMaxTotal) throw new Refused("it is larger than " + (kMaxTotal >> 20) + " MB unpacked");
            }
        } catch (java.util.zip.ZipException e) {
            throw new Refused("it is not a whole .zip (" + e.getMessage() + ")");
        }
        if (files == 0) throw new Refused("the package has no driver (.so) in it");
        String library;
        if (meta == null) {
            // (No meta.json: one library is the driver; more cannot be told apart.)
            final String[] names = work.list();
            if (files != 1 || names == null) throw new Refused("it has no meta.json saying which library is the driver");
            library = names[0];
            info.put("name", shown.replaceAll("(?i)\\.zip$", ""));
            info.put("kind", "library");
        } else {
            library = meta.optString("libraryName", "");
            if (library.isEmpty()) throw new Refused("its meta.json has no libraryName");
            if (!new File(work, library).isFile() || library.contains("/")) {
                throw new Refused("its meta.json names " + library + ", which the package lacks");
            }
            final int minApi = meta.optInt("minApi", 0);
            if (minApi > Build.VERSION.SDK_INT) {
                throw new Refused("it needs Android API " + minApi + "; this phone has " + Build.VERSION.SDK_INT);
            }
            final String name = meta.optString("name", "").trim();
            info.put("name", name.isEmpty() ? shown.replaceAll("(?i)\\.zip$", "") : name);
            info.put("description", meta.optString("description", ""));
            info.put("author", meta.optString("author", ""));
            info.put("version", meta.optString("packageVersion", ""));
            info.put("vendor", meta.optString("vendor", ""));
            info.put("driver_version", meta.optString("driverVersion", ""));
            info.put("min_api", Integer.toString(minApi));
            info.put("kind", "package");
        }
        info.put("library", library);
    }

    private static long copy(InputStream in, OutputStream out, long max, String name) throws IOException, Refused {
        final byte[] buffer = new byte[1 << 16];
        long total = 0;
        for (int n; (n = in.read(buffer)) > 0;) {
            total += n;
            if (total > max) throw new Refused(name + " is larger than " + (max >> 20) + " MB");
            out.write(buffer, 0, n);
        }
        return total;
    }

    /** A 64-bit little-endian ARM shared object, whole, or a refusal. */
    private static void elf(File f) throws IOException, Refused {
        final ByteBuffer head = ByteBuffer.allocate(64).order(ByteOrder.LITTLE_ENDIAN);
        try (InputStream in = new FileInputStream(f)) {
            if (in.read(head.array()) != 64) throw new Refused(f.getName() + " is not a library (too short)");
        }
        if (head.getInt(0) != 0x464C457F || head.get(4) != 2 || head.get(5) != 1 || head.getShort(16) != 3) {
            throw new Refused(f.getName() + " is not a 64-bit shared library");
        }
        if (head.getShort(18) != 183) throw new Refused(f.getName() + " is not for a 64-bit ARM processor");
        final long end = head.getLong(0x28) + (long) (head.getShort(0x3C) & 0xFFFF) * (head.getShort(0x3A) & 0xFFFF);
        if (end > f.length()) throw new Refused(f.getName() + " is cut short");
    }

    private static String sha256(File f) throws Exception {
        final MessageDigest d = MessageDigest.getInstance("SHA-256");
        try (InputStream in = new FileInputStream(f)) {
            final byte[] buffer = new byte[1 << 16];
            for (int n; (n = in.read(buffer)) > 0;) d.update(buffer, 0, n);
        }
        final StringBuilder hex = new StringBuilder();
        for (byte b : d.digest()) hex.append(String.format("%02x", b & 0xFF));
        return hex.toString();
    }

    // ---------------------------------------------------------------- the check (in ":check")

    /**
     * GpuCheckService's part: driver `id` tried (level 1) and, when it answers, the GPU check's report on it, whose
     * verdict must be that the game can run. driver.txt then says ok (with the device and versions) or refused (why).
     */
    static void checkInThisProcess(Context c, String id) {
        final Map<String, String> info = read(info(c, id));
        if (info.isEmpty()) return;
        final Opened o = open(c, id, info, 1);
        if (o.handle == 0) {
            info.put("state", "refused");
            info.put("why", o.why);
        } else {
            info.put("device", o.device);
            info.put("vulkan", o.vulkan);
            info.put("driver", (o.driverName + " " + o.driverInfo).trim());
            info.put("driver_hex", o.version);
            String report;
            try {
                System.loadLibrary("ttt2check");
                report = GpuCheckService.report(o.handle, o.gameName);
            } catch (Throwable e) {
                report = "The check could not run: " + e + "\n";
            }
            try (OutputStream out = new FileOutputStream(new File(folder(c, id), "check.txt"))) {
                out.write((Storage.appInfo(c) + "\n" + report).getBytes(StandardCharsets.UTF_8));
            } catch (IOException e) {
                Log.w(TAG, "driver check: " + e);
            }
            for (String line : report.split("\n")) Log.i(TAG, "driver check " + id + ": " + line);
            String verdict = "";
            for (String line : report.split("\n"))
                if (line.startsWith("Verdict: ")) verdict = line.substring(9);
            if (verdict.startsWith("the game can run")) {
                info.put("state", "ok");
                info.remove("why");
            } else {
                info.put("state", "refused");
                info.put("why", verdict.isEmpty() ? "the check found no device it could judge"
                                                  : verdict.replaceAll("\\.$", ""));
            }
        }
        writeQuietly(info(c, id), info);
    }

    // ---------------------------------------------------------------- opening one

    /** A custom driver opened: handle 0 when it did not pass (why says why), else what it showed. */
    static final class Opened {
        long handle;
        String name = "", why = "", device = "", vulkan = "", driverName = "", driverInfo = "", version = "";
        /** What the game's log calls it (use_vulkan_driver's name): its name, device and versions. */
        String gameName = "";
        /** For the GPU check's "The game takes: ..." line. */
        String said = "";
    }

    /**
     * Driver `id` opened and tried at `level` (1: the install's check, 2: as the game starts: its device). A start
     * (level 2) marks the try: a process that dies in it leaves the mark, and the next start refuses the driver.
     */
    static Opened open(Context c, String id, Map<String, String> info, int level) {
        final Opened o = new Opened();
        o.name = info.containsKey("name") ? info.get("name") : id;
        final String library = info.get("library");
        if (library == null || !new File(folder(c, id), library).isFile()) {
            o.why = "it is not installed any more";
            return o;
        }
        if (level >= 2 && !"ok".equals(info.get("state"))) {
            o.why = "it has not passed the check";
            return o;
        }
        final File mark = tryingMark(c);
        if (level >= 2) {
            final String was = Storage.read(mark, 256);
            mark.delete();
            if (was != null && was.startsWith(id + " ")) {
                o.why = "it ended the app's " + was.substring(id.length() + 1).trim() + " process as it was tried at the last start";
                return o;
            }
            try (OutputStream out = new FileOutputStream(mark)) {
                out.write((id + " " + processName()).getBytes(StandardCharsets.UTF_8));
            } catch (IOException e) {
                Log.w(TAG, "driver: no mark: " + e);
            }
        }
        try {
            System.loadLibrary("ttt2driver");
            final long[] handle = new long[1];
            final String said = openCustom(c.getApplicationInfo().nativeLibraryDir, folder(c, id).getAbsolutePath(),
                                           library, level, handle);
            final String[] part = said.split("\t", -1);
            if (handle[0] != 0 && part.length >= 7 && part[0].equals("ok")) {
                o.handle = handle[0];
                o.device = part[1];
                o.vulkan = part[2];
                o.driverName = part[3];
                o.driverInfo = part[4];
                o.version = part[5];
                final String versions = "Vulkan " + o.vulkan + (o.driverName.isEmpty() ? ", version " + o.version
                                                                                       : ", " + o.driverName + " " + o.driverInfo);
                o.gameName = "custom driver \"" + o.name + "\" (" + o.device + ", " + versions.trim() + ")";
                o.said = "the custom driver \"" + o.name + "\": " + o.device + ", " + versions.trim();
            } else {
                o.why = part.length >= 2 ? part[1] : said;
            }
        } catch (Throwable e) {
            o.why = "it could not be tried (" + e + ")";
        } finally {
            if (level >= 2) mark.delete();
        }
        return o;
    }

    private static String processName() {
        final String name = Application.getProcessName();
        final int colon = name == null ? -1 : name.indexOf(':');
        return colon < 0 ? "main" : name.substring(colon + 1);
    }

    // ---------------------------------------------------------------- falling back

    /**
     * A start whose custom driver failed: Vulkan driver set back to Automatic and the reason kept for the launcher
     * (fallback.txt). The game goes on with Automatic.
     */
    static void fellBack(Context c, String name, String why) {
        Log.w(TAG, "Vulkan: the custom driver \"" + name + "\" did not start (" + why + "): Automatic instead");
        writeQuietly(fallbackNote(c), map("name", name, "why", why, "at", Long.toString(System.currentTimeMillis())));
        Storage.setAppSetting(c, "vulkan_driver", "auto");
    }

    /**
     * The last fall-back's driver name and why, once, if it is from the last ten minutes and the game has not shown it
     * yet (it falls back in the shaders' process too, before the game); null otherwise.
     */
    static String[] unshownFallback(Context c) {
        final Map<String, String> note = read(fallbackNote(c));
        if (note.isEmpty() || "yes".equals(note.get("shown"))) return null;
        long at = 0;
        try {
            at = Long.parseLong(note.containsKey("at") ? note.get("at") : "0");
        } catch (NumberFormatException e) {
            // (an older note: not shown)
        }
        if (System.currentTimeMillis() - at > 10 * 60_000L) return null;
        note.put("shown", "yes");
        writeQuietly(fallbackNote(c), note);
        return new String[] {note.containsKey("name") ? note.get("name") : "", note.containsKey("why") ? note.get("why") : ""};
    }

    // ---------------------------------------------------------------- each driver's pipelines

    /**
     * The game's pipeline cache (cache/ttt2/pipelines.bin) is its driver's: another driver ignores it (its header
     * names the driver) and makes every pipeline again. So each driver keeps its own: before a start, the one of the
     * driver taken (`key`) is put in place and the other's set aside as pipelines-KEY.bin; switching back costs nothing.
     */
    static void pipelinesFor(Context c, String key) {
        final File dir = new File(c.getCacheDir(), "ttt2"), bin = new File(dir, "pipelines.bin"),
                   owner = new File(dir, "pipelines.driver");
        final String text = Storage.read(owner, 256);
        String was = text == null ? "" : text.trim();
        // (A cache from before drivers were named, an app that had only these two: Automatic's, as a rule.)
        if (was.isEmpty() && bin.isFile()) {
            final boolean turnip = new File(c.getApplicationInfo().nativeLibraryDir, "libvulkan_freedreno.so").isFile()
                                   && new File("/dev/kgsl-3d0").exists();
            was = turnip ? "turnip" : "system";
        }
        if (was.equals(key)) {
            if (text == null) writeOwner(owner, key);
            return;
        }
        dir.mkdirs();
        if (!was.isEmpty() && bin.isFile() && !bin.renameTo(new File(dir, "pipelines-" + was + ".bin"))) bin.delete();
        final File mine = new File(dir, "pipelines-" + key + ".bin");
        if (mine.isFile()) {
            if (bin.isFile()) bin.delete();
            mine.renameTo(bin);
        }
        writeOwner(owner, key);
        Log.i(TAG, "pipelines: " + (was.isEmpty() ? "(none)" : was) + (text == null ? " (not named)" : "") + " -> " + key);
    }

    private static void writeOwner(File owner, String key) {
        try (OutputStream out = new FileOutputStream(owner)) {
            out.write(key.getBytes(StandardCharsets.UTF_8));
        } catch (IOException e) {
            Log.w(TAG, "pipelines: " + e);
        }
    }
}
