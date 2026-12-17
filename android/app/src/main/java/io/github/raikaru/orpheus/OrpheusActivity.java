package io.github.raikaru.orpheus;

import android.content.Intent;
import android.net.Uri;
import android.os.Bundle;
import android.os.Binder;
import android.os.ParcelFileDescriptor;
import android.util.Log;
import android.util.SparseBooleanArray;
import android.view.InputDevice;
import android.view.KeyEvent;
import android.view.MotionEvent;
import android.view.View;
import android.hardware.input.InputManager;

import org.libsdl.app.SDLActivity;

import java.io.File;

/**
 * The game: SDL's activity with the port's environment set before libmain.so starts and the touch pad on top of the surface.
 *
 * Launch extras (OrpheusLauncher forwards them; tests pass them with `am start`):
 *   iso, elf   a content:// or file:// URI, or an absolute path. A URI is opened here and handed over as the descriptor "fd:N"
 *              (src/platform/os p4_os_fopen_rb); a path is passed as is. The elf is optional: without it the game reads
 *              SLUS_216.21 from the disc image.
 *   env, env0, env1, ...   one NAME=VALUE each, set as environment variables (the P4PC_* switches the desktop builds read too: P4PC_AUTOPRESS,
 *              P4PC_CAPTURE_FRAMES, P4PC_INPUT, ...).
 *   pad        "0" hides the touch pad.
 *   padedit    "1" opens the pad's layout editor as soon as the pad is up.
 */
public class OrpheusActivity extends SDLActivity {
    private static final String TAG = "orpheus";

    private static native void nativeSetEnv(String name, String value);
    /** The touch pad's analog stick (PadOverlay): the thumb's offset in units of the stick's travel, y down; (0, 0) releases. */
    static native void nativeTouchStick(float x, float y);
    static native void nativeSavePadLayout(String value);
    /** One line into the game's log (boot.log), as "p4pc touchpad: ..." */
    static native void nativeLog(String line);

    private PadOverlay pad;
    private InputManager padDevices;
    /** The touch-controls setting (PadPolicy.AUTO/ON/OFF), and whether a real controller has been used since the last touch of the screen. */
    private int padMode = PadPolicy.AUTO;
    private boolean controllerInUse;
    private final SparseBooleanArray controllerIds = new SparseBooleanArray();
    /** What goes to the game's log once the native side is up (loadPadLayout is its first call). */
    private final StringBuilder pendingLog = new StringBuilder();
    private boolean nativeReady;
    private String initialPadLayout;

    /** Called from the game thread (android_main.c) with the layout string of the settings file. */
    public void loadPadLayout(String value) {
        runOnUiThread(() -> {
            initialPadLayout = value;
            if (pad != null) pad.loadCustomization(value);
            nativeReady = true;
            flushLog();
        });
    }

    /** The in-game Config row "Touch controls" (and nothing else) changes the mode while the game runs. */
    public void setTouchPad(String mode) {
        runOnUiThread(() -> {
            padMode = PadPolicy.parse(mode);
            if (padMode != PadPolicy.AUTO) controllerInUse = false;
            padLog("touch controls: " + PadPolicy.NAMES[padMode]);
            updatePadVisibility();
        });
    }

    private void padLog(String line) {
        Log.i(TAG, "touchpad: " + line);
        pendingLog.append("p4pc touchpad: ").append(line).append('\n');
        flushLog();
    }

    private void flushLog() {
        if (!nativeReady || pendingLog.length() == 0) return;
        for (String line : pendingLog.toString().split("\n")) if (!line.isEmpty()) nativeLog(line);
        pendingLog.setLength(0);
    }

    /** The settings file's text, "" when there is no file. */
    private String settingsText() {
        try {
            final File ini = LogExport.findSettings(getFilesDir(), 0);
            if (ini == null || ini.length() > (1 << 16)) return "";
            final byte[] bytes = new byte[(int) ini.length()];
            try (java.io.FileInputStream in = new java.io.FileInputStream(ini)) {
                int n = 0, got;
                while (n < bytes.length && (got = in.read(bytes, n, bytes.length - n)) > 0) n += got;
                return new String(bytes, 0, n, "UTF-8");
            }
        } catch (Exception e) {
            Log.w(TAG, "cannot read the settings", e);
            return "";
        }
    }

    /** The touch layout in the settings file, "" when there is no file or no layout. */
    private String savedPadLayout() {
        return PadCustomization.fromIni(settingsText());
    }

    public void editPadLayout() {
        runOnUiThread(() -> {
            if (pad != null) pad.startEditing();
        });
    }

    @Override
    public void loadLibraries() {
        super.loadLibraries();
        try {
            setupEnvironment(getIntent());
        } catch (Exception e) {
            Log.e(TAG, "cannot set up the game's environment", e);
        }
    }

    @Override
    protected void onCreate(Bundle savedInstanceState) {
        super.onCreate(savedInstanceState);
        if (!"0".equals(getIntent().getStringExtra("pad"))) {
            // The player's saved layout goes in before the pad is attached, so its first frame is never the default one (the game
            // thread hands the same string over later, loadPadLayout, once it is running).
            padMode = PadPolicy.modeFromIni(settingsText());
            pad = new PadOverlay(this, initialPadLayout != null ? initialPadLayout : savedPadLayout());
            pad.editListener = this::updatePadVisibility;
            SDLActivity.mLayout.addView(pad);
            padLog("touch controls: " + PadPolicy.NAMES[padMode] + "\n" + PadOverlay.describeDevices().trim().replace("\n", "\np4pc touchpad: "));
            padDevices = (InputManager) getSystemService(INPUT_SERVICE);
            padDevices.registerInputDeviceListener(padDeviceListener, null);
            updatePadVisibility();
            if ("1".equals(getIntent().getStringExtra("padedit"))) pad.post(() -> pad.startEditing());
        }
    }

    /** The pad watches every touch (never consuming one): two fingers held on empty screen open the settings even when CONFIG is hidden. */
    @Override
    public boolean dispatchTouchEvent(MotionEvent event) {
        if (pad != null) {
            // a finger on the screen means the player is not on the controller: in auto mode the pad comes back
            if (event.getActionMasked() == MotionEvent.ACTION_DOWN && controllerInUse && event.isFromSource(InputDevice.SOURCE_TOUCHSCREEN)) {
                controllerInUse = false;
                padLog("touch: the pad is back");
                updatePadVisibility();
            }
            pad.watchTouches(event);
        }
        return super.dispatchTouchEvent(event);
    }

    /** A button press or a stick push from a real controller (not from a fingerprint reader or another device that claims to be a gamepad) means one is in use. */
    @Override
    public boolean dispatchKeyEvent(KeyEvent event) {
        if (pad != null && event.getAction() == KeyEvent.ACTION_DOWN && event.getRepeatCount() == 0) noteController(event.getDevice());
        return super.dispatchKeyEvent(event);
    }

    @Override
    public boolean dispatchGenericMotionEvent(MotionEvent event) {
        if (pad != null && (event.getSource() & InputDevice.SOURCE_JOYSTICK) == InputDevice.SOURCE_JOYSTICK && event.getActionMasked() == MotionEvent.ACTION_MOVE) {
            final int[] axes = {MotionEvent.AXIS_X, MotionEvent.AXIS_Y, MotionEvent.AXIS_Z, MotionEvent.AXIS_RZ, MotionEvent.AXIS_HAT_X, MotionEvent.AXIS_HAT_Y,
                                MotionEvent.AXIS_LTRIGGER, MotionEvent.AXIS_RTRIGGER};
            for (int axis : axes) {
                if (Math.abs(event.getAxisValue(axis)) > 0.5f) { noteController(event.getDevice()); break; }
            }
        }
        return super.dispatchGenericMotionEvent(event);
    }

    private void noteController(InputDevice device) {
        if (device == null || controllerInUse) return;
        int i = controllerIds.indexOfKey(device.getId());
        if (i < 0) {
            controllerIds.put(device.getId(), PadOverlay.isController(device));
            i = controllerIds.indexOfKey(device.getId());
        }
        if (!controllerIds.valueAt(i)) return;
        controllerInUse = true;
        padLog("controller in use: \"" + device.getName() + "\"");
        updatePadVisibility();
    }

    private final InputManager.InputDeviceListener padDeviceListener = new InputManager.InputDeviceListener() {
        @Override public void onInputDeviceAdded(int id) { devicesChanged(); }
        @Override public void onInputDeviceRemoved(int id) { devicesChanged(); }
        @Override public void onInputDeviceChanged(int id) { devicesChanged(); }
    };

    private void devicesChanged() {
        controllerIds.clear();
        if (controllerInUse && !PadOverlay.hasGamepad()) controllerInUse = false; // the controller was unplugged or switched off
        padLog(PadOverlay.describeDevices().trim().replace("\n", "\np4pc touchpad: "));
        updatePadVisibility();
    }

    /** Shown unless the mode is off, or auto with a real controller in use; always while the layout editor is open. */
    private void updatePadVisibility() {
        if (pad == null) return;
        final boolean show = PadPolicy.visible(padMode, controllerInUse) || pad.isEditing();
        final int want = show ? View.VISIBLE : View.GONE;
        if (pad.getVisibility() == want) return;
        pad.setVisibility(want);
        padLog("pad " + (show ? "shown" : "hidden") + " (mode " + PadPolicy.NAMES[padMode] + ", controller in use " + (controllerInUse ? "yes" : "no") + ")");
    }

    @Override
    protected void onResume() {
        super.onResume();
        if (pad != null) {
            if (controllerInUse && !PadOverlay.hasGamepad()) controllerInUse = false;
            updatePadVisibility();
        }
    }

    @Override
    protected void onDestroy() {
        if (padDevices != null) {
            padDevices.unregisterInputDeviceListener(padDeviceListener);
            padDevices = null;
        }
        super.onDestroy();
    }

    /** Called synchronously from the native error UI before its drained exit. */
    public boolean prepareRestart() {
        Intent game = new Intent(getIntent());
        // Keep URI strings and grants, not native descriptors opened by this process.
        Bundle original = game.getExtras();
        if (original != null) {
            for (String key : original.keySet()) {
                Object value = original.get(key);
                if (!(value instanceof String)) continue;
                String text = (String) value;
                if ((key.equals("iso") || key.equals("elf")) && text.startsWith("fd:") ||
                    key.startsWith("env") && (text.startsWith("P4PC_ISO=fd:") || text.startsWith("P4PC_ELF=fd:"))) {
                    Log.e(TAG, "restart cannot reopen a process-local file descriptor");
                    return false;
                }
            }
        }
        game.setClass(this, OrpheusActivity.class);
        Bundle rendezvous = new Bundle();
        rendezvous.putBinder("gameLifetime", new Binder());
        rendezvous.putParcelable("gameIntent", game);
        Intent restart = new Intent(this, OrpheusRestartActivity.class);
        restart.putExtras(rendezvous);
        restart.addFlags(Intent.FLAG_ACTIVITY_NEW_TASK | Intent.FLAG_ACTIVITY_CLEAR_TASK);
        try {
            startActivity(restart);
            Log.i(TAG, "restart prepared");
            return true;
        } catch (RuntimeException failure) {
            Log.e(TAG, "cannot prepare fresh-process restart", failure);
            return false;
        }
    }

    private void setupEnvironment(Intent in) throws Exception {
        final File files = getFilesDir();
        final File saves = new File(files, "saves");
        final String iso = in.getStringExtra("iso");
        final String elf = in.getStringExtra("elf");

        saves.mkdirs();
        nativeSetEnv("P4PC_SAVE_DIR", saves.getPath());
        nativeSetEnv("P4PC_LOG_FILE", new File(files, "boot.log").getPath());
        nativeSetEnv("P4PC_LOGCAT", "1"); // the log goes to logcat as well, unless a test launch says env0=P4PC_LOGCAT=0
        try { // the app's version, for the log's header (the native side has no other way to know which build it is)
            final android.content.pm.PackageInfo info = getPackageManager().getPackageInfo(getPackageName(), 0);
            final long code = android.os.Build.VERSION.SDK_INT >= 28 ? info.getLongVersionCode() : info.versionCode;
            nativeSetEnv("P4PC_APP_VERSION", info.versionName + " (code " + code + ")");
        } catch (Exception e) {
            Log.w(TAG, "cannot read the app's version", e);
        }
        if (iso != null) nativeSetEnv("P4PC_ISO", open(iso));
        if (elf != null && !elf.isEmpty()) nativeSetEnv("P4PC_ELF", open(elf));
        final Bundle extras = in.getExtras();
        if (extras != null) {
            for (String key : extras.keySet()) {
                // env, env0, env1, ...: one NAME=VALUE each (an adb shell line cannot carry a newline-separated list safely)
                final String line = key.startsWith("env") ? String.valueOf(extras.get(key)) : null;
                final int eq = line == null ? -1 : line.indexOf('=');
                if (eq > 0) nativeSetEnv(line.substring(0, eq).trim(), line.substring(eq + 1));
            }
        }
    }

    /** A file the game reads: a path stays a path, a URI becomes an open descriptor ("fd:N") that the native side duplicates. */
    private String open(String name) throws Exception {
        if (name.startsWith("/")) {
            return name;
        }
        final ParcelFileDescriptor fd = getContentResolver().openFileDescriptor(Uri.parse(name), "r");
        if (fd == null) {
            throw new java.io.FileNotFoundException(name);
        }
        return "fd:" + fd.detachFd();
    }
}
