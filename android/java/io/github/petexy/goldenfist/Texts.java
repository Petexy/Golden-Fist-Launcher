package io.github.petexy.goldenfist;

import android.content.Intent;

import java.util.HashMap;
import java.util.Map;

/**
 * The texts the app's Java shows (the build's and the importer's notifications and error lines, the game's "back
 * again"), in the launcher's language. The launcher's catalogs are in its C++ (launcher/i18n): it hands the texts
 * over, translated, with each start (an intent's "texts": KEY, TEXT, KEY, TEXT...; backend_android.cpp java_texts).
 * The English here is only for a start without them (adb, a test).
 */
final class Texts {
    private final Map<String, String> texts = new HashMap<>();

    Texts(String[] pairs) {
        if (pairs == null) return;
        for (int i = 0; i + 1 < pairs.length; i += 2) texts.put(pairs[i], pairs[i + 1]);
    }

    static Texts of(Intent intent) {
        return new Texts(intent == null ? null : intent.getStringArrayExtra("texts"));
    }

    /** The text of `key`, `english` when the launcher gave none. */
    String get(String key, String english) {
        final String t = texts.get(key);
        return t == null || t.isEmpty() ? english : t;
    }

    /** The same, its {name} placeholders filled (name, value, name, value...). */
    String get(String key, String english, String... values) {
        String t = get(key, english);
        for (int i = 0; i + 1 < values.length; i += 2) t = t.replace("{" + values[i] + "}", values[i + 1]);
        return t;
    }

    /** Whether the launcher gave a text for `key`. */
    boolean has(String key) {
        return texts.containsKey(key);
    }
}
