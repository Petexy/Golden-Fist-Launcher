package io.github.petexy.goldenfist;

import android.app.Activity;
import android.os.Bundle;
import android.util.Log;
import android.widget.Button;
import android.widget.LinearLayout;
import android.widget.TextView;

import java.io.File;
import java.io.FileOutputStream;
import java.nio.charset.StandardCharsets;

/**
 * What the phone's Vulkan driver offers of what the game needs, and the ways the game would take around what it
 * lacks (libttt2check.so, the rules of the game's renderer). In the ":check" process: a driver that crashes ends
 * only this page. The report is kept in files/logs/gpu-check.txt, which the launcher shares.
 */
public class GpuCheckActivity extends Activity {
    private static final String TAG = "GoldenFist";

    static native String report();

    @Override
    protected void onCreate(Bundle savedInstanceState) {
        super.onCreate(savedInstanceState);
        final LinearLayout page = Ui.page(this, getString(R.string.gpu_check));
        final TextView text = Ui.text(this, "Asking the driver...");
        text.setTypeface(android.graphics.Typeface.MONOSPACE);
        text.setTextIsSelectable(true);
        page.addView(text);
        final Button share = Ui.button(this, "Share the report", v -> Ui.share(this, Storage.gpuReport(this), "GPU check"));
        share.setEnabled(false);
        page.addView(share);
        page.addView(Ui.button(this, "Back", v -> finish()));
        setContentView(Ui.scroll(this, page));

        new Thread(() -> {
            String result;
            try {
                System.loadLibrary("ttt2check");
                result = report();
            } catch (Throwable e) {
                result = "The check could not run: " + e;
            }
            result = Storage.appInfo(this) + "\n" + result;
            for (String line : result.split("\n")) Log.i(TAG, "gpu check: " + line);
            try {
                final File out = Storage.gpuReport(this);
                out.getParentFile().mkdirs();
                try (FileOutputStream f = new FileOutputStream(out)) {
                    f.write(result.getBytes(StandardCharsets.UTF_8));
                }
            } catch (Exception e) {
                Log.w(TAG, "gpu check: not saved: " + e);
            }
            final String shown = result;
            runOnUiThread(() -> {
                text.setText(shown);
                share.setEnabled(true);
                share.requestFocus();
            });
        }, "gpu-check").start();
    }
}
