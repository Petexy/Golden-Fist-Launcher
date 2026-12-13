package io.github.petexy.goldenfist;

import android.app.Activity;
import android.content.ClipData;
import android.content.Intent;
import android.graphics.Color;
import android.graphics.drawable.GradientDrawable;
import android.graphics.drawable.StateListDrawable;
import android.util.TypedValue;
import android.view.Gravity;
import android.view.View;
import android.widget.Button;
import android.widget.LinearLayout;
import android.widget.ScrollView;
import android.widget.TextView;
import android.widget.Toast;

import java.io.File;

/** The launcher's few views, made in code: big buttons for touch, a clear focus for a controller's D-pad. */
final class Ui {
    private Ui() {}

    static final int CRIMSON = 0xFFB0122B, BLUE = 0xFF1C4E9A, TEXT = 0xFFF2F2F2, DIM = 0xFFB8B8B8;

    static int dp(Activity a, float v) {
        return Math.round(TypedValue.applyDimension(TypedValue.COMPLEX_UNIT_DIP, v, a.getResources().getDisplayMetrics()));
    }

    static LinearLayout page(Activity a, String title) {
        final LinearLayout page = new LinearLayout(a);
        page.setOrientation(LinearLayout.VERTICAL);
        final int pad = dp(a, 20);
        page.setPadding(pad, pad, pad, pad);
        final TextView heading = new TextView(a);
        heading.setText(title);
        heading.setTextColor(TEXT);
        heading.setTextSize(TypedValue.COMPLEX_UNIT_SP, 26);
        heading.setPadding(0, 0, 0, dp(a, 12));
        page.addView(heading);
        return page;
    }

    static ScrollView scroll(Activity a, View content) {
        final ScrollView s = new ScrollView(a);
        s.setFillViewport(true);
        s.setFitsSystemWindows(true); // (Android 15 draws apps under the system's bars: kept clear of them)
        s.addView(content);
        return s;
    }

    static TextView text(Activity a, String s) {
        final TextView t = new TextView(a);
        t.setText(s);
        t.setTextColor(DIM);
        t.setTextSize(TypedValue.COMPLEX_UNIT_SP, 15);
        t.setPadding(0, dp(a, 4), 0, dp(a, 8));
        return t;
    }

    private static GradientDrawable shape(Activity a, int fill, int stroke) {
        final GradientDrawable d = new GradientDrawable();
        d.setColor(fill);
        d.setCornerRadius(dp(a, 6));
        if (stroke != 0) d.setStroke(dp(a, 3), stroke);
        return d;
    }

    static Button button(Activity a, String label, View.OnClickListener click) {
        final Button b = new Button(a);
        b.setText(label);
        b.setAllCaps(false);
        b.setTextColor(TEXT);
        b.setTextSize(TypedValue.COMPLEX_UNIT_SP, 18);
        b.setGravity(Gravity.CENTER_VERTICAL | Gravity.START);
        final int pad = dp(a, 16);
        b.setPadding(pad, pad, pad, pad);
        b.setMinHeight(dp(a, 56));
        final StateListDrawable bg = new StateListDrawable();
        bg.addState(new int[] {-android.R.attr.state_enabled}, shape(a, 0xFF3A3A3A, 0));
        bg.addState(new int[] {android.R.attr.state_focused}, shape(a, CRIMSON, Color.WHITE));
        bg.addState(new int[] {android.R.attr.state_pressed}, shape(a, CRIMSON, 0));
        bg.addState(new int[] {}, shape(a, BLUE, 0));
        b.setBackground(bg);
        b.setFocusable(true);
        b.setOnClickListener(click);
        final LinearLayout.LayoutParams lp = new LinearLayout.LayoutParams(LinearLayout.LayoutParams.MATCH_PARENT,
                                                                           LinearLayout.LayoutParams.WRAP_CONTENT);
        lp.topMargin = dp(a, 8);
        b.setLayoutParams(lp);
        return b;
    }

    /** The system's share sheet for one of the logs (read by a grant to the app chosen). */
    static void share(Activity a, File log, String what) {
        if (!log.isFile()) {
            Toast.makeText(a, "There is no " + what + " yet", Toast.LENGTH_SHORT).show();
            return;
        }
        final Intent send = new Intent(Intent.ACTION_SEND);
        send.setType("text/plain");
        send.putExtra(Intent.EXTRA_SUBJECT, a.getString(R.string.app_name) + ": " + log.getName());
        send.putExtra(Intent.EXTRA_STREAM, FileShareProvider.uri(log));
        send.setClipData(ClipData.newRawUri(log.getName(), FileShareProvider.uri(log)));
        send.addFlags(Intent.FLAG_GRANT_READ_URI_PERMISSION);
        a.startActivity(Intent.createChooser(send, "Share " + log.getName()));
    }
}
