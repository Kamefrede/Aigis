package io.github.raikaru.orpheus;

import android.app.Activity;
import android.app.DownloadManager;
import android.content.Intent;
import android.content.SharedPreferences;
import android.net.Uri;
import android.os.Bundle;
import android.os.ParcelFileDescriptor;
import android.view.Gravity;
import android.view.View;
import android.widget.Button;
import android.widget.LinearLayout;
import android.widget.TextView;
import android.widget.Toast;

import java.io.File;

/**
 * Setup screen: the user picks the disc image of their own copy of Persona 3 FES (USA) through the Storage Access Framework document picker. The grant
 * is persisted, so the next launch starts without asking. Nothing is copied; the game reads the picked document through a descriptor (OrpheusActivity),
 * and the game executable is read from the disc image. A launch with an `iso` extra (tests) skips this screen and forwards its extras to the game.
 *
 * After a native crash a banner (never a dialog) offers the crash report, the same zip as "Export logs".
 *
 * The picked file is checked at once (libdisccheck.so, the same rules and sentences as the game's own start: src/platform/files/disc_check.c): the setup screen says in plain words
 * what is wrong with a copy that is cut short, a file that is not an .iso, or another game's disc, and Start stays disabled until the file passes.
 */
public class OrpheusLauncher extends Activity {
    private static final int REQ_ISO = 1;
    private static final int REQ_LOGS = 3;
    private static final String PREFS = "orpheus";
    private static final String UNREADABLE = "Orpheus can't read this file. Check that it is still there, then pick it again.";

    /** String[3]{status, message, warning} for the disc image behind the descriptor (taken over; -1 for a file that could not be opened); status "ok" = usable. */
    private static native String[] nativeCheckDisc(int fd);

    private static boolean checkLoaded;

    static {
        try {
            System.loadLibrary("disccheck");
            checkLoaded = true;
        } catch (UnsatisfiedLinkError e) {
            android.util.Log.w("orpheus", "the disc image check is not available; the game checks the file when it starts", e);
        }
    }

    private SharedPreferences prefs;
    private int checkSeq;
    private TextView note;
    private TextView status;
    private Button start;
    private LinearLayout crashBanner;
    private TextView reportInfo;
    private Button openDownloads;
    private Button touchPad;

    @Override
    protected void onCreate(Bundle b) {
        super.onCreate(b);
        prefs = getSharedPreferences(PREFS, MODE_PRIVATE);

        final Intent in = getIntent();
        if (in.hasExtra("iso")) {
            launch(in.getStringExtra("iso"), in.getStringExtra("elf"), in);
            return;
        }

        final LinearLayout col = new LinearLayout(this);
        col.setOrientation(LinearLayout.VERTICAL);
        col.setGravity(Gravity.CENTER);
        col.setPadding(48, 48, 48, 48);
        col.addView(buildCrashBanner());
        final TextView title = new TextView(this);
        title.setText("Orpheus");
        title.setTextSize(28);
        col.addView(title);
        final TextView about = new TextView(this);
        about.setText("A native port of Shin Megami Tensei: Persona 3 FES. It plays from your own disc image of the USA release; no game data is in this app.");
        about.setTextSize(14);
        col.addView(about);
        status = new TextView(this);
        status.setPadding(0, 32, 0, 32);
        col.addView(status);
        note = new TextView(this);
        note.setPadding(0, 0, 0, 32);
        note.setVisibility(View.GONE);
        col.addView(note);
        col.addView(button("Choose disc image (.iso)", REQ_ISO));
        start = new Button(this);
        start.setText("Start");
        start.setOnClickListener(v -> launch(prefs.getString("iso", null), null, getIntent()));
        col.addView(start);
        touchPad = new Button(this);
        touchPad.setOnClickListener(v -> cycleTouchPad());
        col.addView(touchPad);
        final TextView touchPadHelp = new TextView(this);
        touchPadHelp.setText("Auto shows the on-screen pad and hides it only while a game controller is in use. In the game, the same setting is in the settings file ([input] touch_pad).");
        touchPadHelp.setTextSize(12);
        col.addView(touchPadHelp);
        final Button logs = new Button(this);
        logs.setText("Export logs (for a bug report)");
        logs.setOnClickListener(v -> exportLogs());
        col.addView(logs);
        reportInfo = new TextView(this);
        reportInfo.setVisibility(View.GONE);
        col.addView(reportInfo);
        openDownloads = new Button(this);
        openDownloads.setText("Open Downloads folder");
        openDownloads.setVisibility(View.GONE);
        openDownloads.setOnClickListener(v -> openDownloadsFolder());
        col.addView(openDownloads);
        // the buttons do not fit a phone held sideways: the screen scrolls
        final android.widget.ScrollView scroll = new android.widget.ScrollView(this);
        scroll.setFillViewport(true);
        scroll.addView(col);
        setContentView(scroll);
        refresh();
        refreshTouchPad();
        refreshCrashBanner();
    }

    // ---- the crash notice: a banner in the launcher, not a dialog ----

    /** The time of the last native crash report, or 0: the notice is pending while it is newer than the one the player saved or dismissed. */
    private long crashStamp() {
        final File crash = new File(getFilesDir(), "p4pc-crash.log");
        return crash.length() > 0 ? crash.lastModified() : 0;
    }

    private LinearLayout buildCrashBanner() {
        crashBanner = new LinearLayout(this);
        crashBanner.setOrientation(LinearLayout.VERTICAL);
        crashBanner.setPadding(0, 0, 0, 32);
        final TextView text = new TextView(this);
        text.setText("The last run stopped unexpectedly. Save a crash report (the logs, your settings without any path, and your device facts; never saves "
                + "or the disc image) and attach it to an issue at github.com/Raikaru/Orpheus/issues.");
        crashBanner.addView(text);
        final Button save = new Button(this);
        save.setText("Save crash report");
        save.setOnClickListener(v -> exportLogs());
        crashBanner.addView(save);
        final Button dismiss = new Button(this);
        dismiss.setText("Dismiss");
        dismiss.setOnClickListener(v -> {
            prefs.edit().putLong("crashShown", crashStamp()).apply();
            refreshCrashBanner();
        });
        crashBanner.addView(dismiss);
        return crashBanner;
    }

    private void refreshCrashBanner() {
        final long stamp = crashStamp();
        crashBanner.setVisibility(stamp != 0 && prefs.getLong("crashShown", 0) != stamp ? View.VISIBLE : View.GONE);
    }

    private void openDownloadsFolder() {
        try {
            startActivity(new Intent(DownloadManager.ACTION_VIEW_DOWNLOADS).addFlags(Intent.FLAG_ACTIVITY_NEW_TASK));
        } catch (RuntimeException e) {
            Toast.makeText(this, "Open your file manager and look in Downloads (or where you saved it).", Toast.LENGTH_LONG).show();
        }
    }

    private Button button(String label, int req) {
        final Button btn = new Button(this);
        btn.setText(label);
        btn.setOnClickListener(v -> {
            final Intent pick = new Intent(Intent.ACTION_OPEN_DOCUMENT);
            pick.addCategory(Intent.CATEGORY_OPENABLE);
            pick.setType("*/*");
            pick.addFlags(Intent.FLAG_GRANT_READ_URI_PERMISSION | Intent.FLAG_GRANT_PERSISTABLE_URI_PERMISSION);
            startActivityForResult(pick, req);
        });
        return btn;
    }

    @Override
    protected void onActivityResult(int req, int result, Intent data) {
        super.onActivityResult(req, result, data);
        if (result != RESULT_OK || data == null || data.getData() == null) {
            return;
        }
        final Uri uri = data.getData();
        if (req == REQ_LOGS) {
            writeLogs(uri);
            return;
        }
        getContentResolver().takePersistableUriPermission(uri, Intent.FLAG_GRANT_READ_URI_PERMISSION);
        prefs.edit().putString("iso", uri.toString()).apply();
        refresh();
    }

    /** Asks where to save the logs (the system file dialog, so the player can pick Downloads or a cloud folder), then writes the zip there. */
    private void exportLogs() {
        if (!LogExport.hasLogs(this)) {
            // the device facts are still worth sending
            Toast.makeText(this, "No game log yet: start the game once, then export.", Toast.LENGTH_LONG).show();
        }
        final Intent save = new Intent(Intent.ACTION_CREATE_DOCUMENT);
        save.addCategory(Intent.CATEGORY_OPENABLE);
        save.setType("application/zip");
        save.putExtra(Intent.EXTRA_TITLE, LogExport.suggestedName());
        try {
            startActivityForResult(save, REQ_LOGS);
        } catch (RuntimeException e) {
            Toast.makeText(this, "No file manager is available to save the logs: " + e.getMessage(), Toast.LENGTH_LONG).show();
        }
    }

    private void writeLogs(Uri uri) {
        try (java.io.OutputStream out = getContentResolver().openOutputStream(uri)) {
            if (out == null) throw new java.io.IOException("the file could not be opened");
            final java.util.List<String> names = LogExport.write(this, out);
            Toast.makeText(this, "Saved " + names.size() + " files. Attach the zip to your bug report.", Toast.LENGTH_LONG).show();
            // where it went, a way to its folder, and what to do with it; a saved crash report is a handled crash notice
            reportInfo.setText("Saved: " + uri.getLastPathSegment() + "\nAttach this zip to an issue at github.com/Raikaru/Orpheus/issues.");
            reportInfo.setVisibility(View.VISIBLE);
            openDownloads.setVisibility(View.VISIBLE);
            prefs.edit().putLong("crashShown", crashStamp()).apply();
            refreshCrashBanner();
        } catch (Exception e) {
            Toast.makeText(this, "Could not save the logs: " + e.getMessage(), Toast.LENGTH_LONG).show();
        }
    }

    private boolean readable(String uri) {
        if (uri == null) return false;
        try (ParcelFileDescriptor fd = getContentResolver().openFileDescriptor(Uri.parse(uri), "r")) {
            return fd != null;
        } catch (Exception e) {
            return false;
        }
    }

    /** The disc check of the picked document: {status, message, warning}. Runs off the UI thread (a descriptor behind an SD card or a cloud provider can be slow to answer). */
    private String[] checkDisc(String uri) {
        if (!checkLoaded) {
            // no native check: what the setup screen did before it existed (the game checks the file when it starts)
            return readable(uri) ? new String[] {"ok", "", ""} : new String[] {"unreadable", UNREADABLE, ""};
        }
        ParcelFileDescriptor pfd = null;
        try {
            pfd = getContentResolver().openFileDescriptor(Uri.parse(uri), "r");
        } catch (Exception e) {
            android.util.Log.w("orpheus", "cannot open the disc image: " + e);
        }
        final String[] result = nativeCheckDisc(pfd != null ? pfd.detachFd() : -1);
        android.util.Log.i("orpheus", "disc image check: " + (result != null ? result[0] + " " + result[1] + result[2] : "no answer"));
        return result != null ? result : new String[] {"ok", "", ""};
    }

    private void refresh() {
        final String uri = prefs.getString("iso", null);
        final String saves = "\nSaves: " + getFilesDir() + "/saves";
        final int seq = ++checkSeq;
        start.setEnabled(false);
        note.setVisibility(View.GONE);
        if (uri == null) {
            status.setText("Disc image: not chosen" + saves);
            return;
        }
        status.setText("Disc image: checking..." + saves);
        new Thread(() -> {
            final String[] result = checkDisc(uri);
            runOnUiThread(() -> {
                if (seq != checkSeq) return; // a newer pick or refresh has its own answer coming
                final boolean usable = "ok".equals(result[0]);
                status.setText("Disc image: " + (usable ? "ready" : "can't be used") + saves);
                start.setEnabled(usable);
                final String text = usable ? result[2] : result[1];
                note.setText(text);
                note.setTextColor(usable ? 0xFFFFC107 : 0xFFFF6B6B);
                note.setVisibility(text.isEmpty() ? View.GONE : View.VISIBLE);
            });
        }, "disc-check").start();
    }

    // ---- the touch pad setting: [input] touch_pad in the game's own settings file (auto, on, off), read/written through PadPolicy ----

    private File settingsFile() {
        return LogExport.findSettings(getFilesDir(), 0);
    }

    private String settingsText(File ini) {
        if (ini == null || ini.length() > (1 << 16)) return "";
        try {
            final byte[] bytes = new byte[(int) ini.length()];
            int n = 0, got;
            try (java.io.FileInputStream in = new java.io.FileInputStream(ini)) {
                while (n < bytes.length && (got = in.read(bytes, n, bytes.length - n)) > 0) n += got;
            }
            return new String(bytes, 0, n, "UTF-8");
        } catch (Exception e) {
            return "";
        }
    }

    private void refreshTouchPad() {
        if (touchPad == null) return;
        final int mode = PadPolicy.modeFromIni(settingsText(settingsFile()));
        touchPad.setText("Touch controls: " + PadPolicy.label(mode));
    }

    private void cycleTouchPad() {
        final File ini = settingsFile();
        final int mode = PadPolicy.modeFromIni(settingsText(ini));
        final int next = PadPolicy.next(mode);
        final File target = ini != null ? ini : new File(getFilesDir(), "orpheus.ini");
        try (java.io.FileOutputStream out = new java.io.FileOutputStream(target)) {
            out.write(PadPolicy.withMode(settingsText(ini), next).getBytes("UTF-8"));
        } catch (Exception e) {
            android.util.Log.w("orpheus", "cannot save touch controls setting", e);
        }
        refreshTouchPad();
    }

    private void launch(String iso, String elf, Intent from) {
        final Intent g = new Intent(this, OrpheusActivity.class);
        if (from != null && from.getExtras() != null) {
            g.putExtras(from.getExtras());
        }
        g.putExtra("iso", iso);
        if (elf != null) g.putExtra("elf", elf);
        startActivity(g);
        finish();
    }
}
