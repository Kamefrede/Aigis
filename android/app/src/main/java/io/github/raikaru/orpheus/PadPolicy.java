package io.github.raikaru.orpheus;

import java.util.Locale;

/**
 * When the on-screen touch pad is shown (issue 56: a Xiaomi/HyperOS phone lists a non-virtual input device whose sources say "gamepad" (a fingerprint reader,
 * an IR blaster, a game-turbo trigger driver), and the old rule "any such device hides the pad" left the player with no controls and, with the pad gone, no
 * way to the settings either).
 *
 * The setting is `touch_pad` under `[input]` of p4pc.ini (the in-game Config row "Touch controls" and the launcher's button write it):
 *   auto  (default) the pad is shown, and hidden only while a real game controller is in use: a connected device that has gamepad buttons and a stick or
 *         d-pad, and that has sent a button press or a stick push since the last touch of the screen. A touch brings the pad back.
 *   on    the pad is always shown.
 *   off   the pad is never shown (two fingers held on the screen still open the settings).
 * No Android classes here: a host JDK tests it (tests/PadPolicyTest.java).
 */
final class PadPolicy {
    private PadPolicy() {}

    static final int AUTO = 0, ON = 1, OFF = 2;
    static final String[] NAMES = {"auto", "on", "off"};

    // InputDevice source bits (android.view.InputDevice), copied so that this class needs no Android jar
    static final int SOURCE_KEYBOARD = 0x101, SOURCE_DPAD = 0x201, SOURCE_GAMEPAD = 0x401, SOURCE_JOYSTICK = 0x1000010;

    /** The mode in the settings text's `[input] touch_pad` line: AUTO when the line is missing or not one of the three words. */
    static int modeFromIni(String text) {
        if (text == null) return AUTO;
        String section = "";
        for (String line : text.split("\n", -1)) {
            final String t = line.trim();
            if (t.startsWith("[")) {
                final int close = t.indexOf(']');
                section = close > 0 ? t.substring(1, close).trim().toLowerCase(Locale.ROOT) : "";
            } else if (section.equals("input") && !t.startsWith("#") && !t.startsWith(";")) {
                final int eq = t.indexOf('=');
                if (eq > 0 && t.substring(0, eq).trim().equalsIgnoreCase("touch_pad")) return parse(valueOf(t.substring(eq + 1)));
            }
        }
        return AUTO;
    }

    static int parse(String word) {
        final String w = word == null ? "" : word.trim().toLowerCase(Locale.ROOT);
        if (w.equals("on") || w.equals("1") || w.equals("always")) return ON;
        if (w.equals("off") || w.equals("0") || w.equals("never")) return OFF;
        return AUTO;
    }

    /** The next mode in the order auto, on, off (the Config row and the launcher button cycle through it). */
    static int next(int mode) { return mode == AUTO ? ON : mode == ON ? OFF : AUTO; }

    static String label(int mode) { return mode == ON ? "Always show" : mode == OFF ? "Hidden" : "Auto"; }

    /**
     * The settings text with `[input] touch_pad = <mode>`: the line replaced where it is, else added at the end of the [input] section (a missing section
     * is added at the end of the text); every other byte, comments included, is kept.
     */
    static String withMode(String text, int mode) {
        final String line = "touch_pad = " + NAMES[mode];
        final String[] lines = (text == null ? "" : text).split("\n", -1);
        final StringBuilder out = new StringBuilder();
        String section = "";
        int insertAt = -1; // the index in `lines` after the last line of the [input] section
        boolean done = false;
        for (int i = 0; i < lines.length; i++) {
            final String t = lines[i].trim();
            if (t.startsWith("[")) {
                final int close = t.indexOf(']');
                section = close > 0 ? t.substring(1, close).trim().toLowerCase(Locale.ROOT) : "";
            } else if (section.equals("input")) {
                if (!t.isEmpty()) insertAt = i + 1;
                final int eq = t.indexOf('=');
                if (!done && !t.startsWith("#") && !t.startsWith(";") && eq > 0 && t.substring(0, eq).trim().equalsIgnoreCase("touch_pad")) {
                    lines[i] = line + (lines[i].endsWith("\r") ? "\r" : "");
                    done = true;
                }
            }
        }
        if (done) return String.join("\n", lines);
        if (insertAt < 0) {
            final StringBuilder s = new StringBuilder(text == null ? "" : text);
            if (s.length() > 0 && s.charAt(s.length() - 1) != '\n') s.append('\n');
            return s.append("\n[input]\n").append(line).append('\n').toString();
        }
        final boolean crlf = lines[insertAt - 1].endsWith("\r");
        for (int i = 0; i < lines.length; i++) {
            if (i == insertAt) out.append(line).append(crlf ? "\r" : "").append('\n');
            out.append(lines[i]);
            if (i < lines.length - 1) out.append('\n');
        }
        if (insertAt == lines.length) out.append('\n').append(line);
        return out.toString();
    }

    private static String valueOf(String raw) {
        String value = raw;
        for (int i = 1; i < value.length(); i++) { // an inline comment starts at a ; or # after a space or tab (the game's rule)
            final char c = value.charAt(i);
            if ((c == ';' || c == '#') && (value.charAt(i - 1) == ' ' || value.charAt(i - 1) == '\t')) {
                value = value.substring(0, i);
                break;
            }
        }
        return value.trim();
    }

    /**
     * Whether an input device is a game controller the player could be playing with. Not a virtual device; its sources say gamepad or joystick; it has
     * a face button (A, B, X, Y or button 1) and a stick or a d-pad; and its name is not that of a sensor, fingerprint reader or remapper input. Phones list
     * devices that claim "gamepad" for other reasons (issue 56), and this is the check that they fail.
     */
    static boolean isController(String name, int sources, boolean virtual, boolean faceButton, boolean stickOrDpad) {
        if (virtual) return false;
        if ((sources & SOURCE_GAMEPAD) != SOURCE_GAMEPAD && (sources & SOURCE_JOYSTICK) != SOURCE_JOYSTICK) return false;
        if (!faceButton || !stickOrDpad) return false;
        return !sensorName(name);
    }

    /** Names of devices that are not controllers whatever they claim: fingerprint readers, IR blasters, gyro and other sensors, power and volume keys. */
    static boolean sensorName(String name) {
        if (name == null) return false;
        final String n = name.toLowerCase(Locale.ROOT);
        final String[] words = {"fingerprint", "fpc", "goodix", "gf_input", "sensor", "gyro", "accel", "gpio-keys", "qpnp", "pwrkey",
                                "infrared", "irda", "mi_ir", "proximity", "xiaomi-touch", "haptic"};
        for (String w : words) if (n.contains(w)) return true;
        return n.equals("ir");
    }

    /** Whether the pad is on the screen, given the mode and whether a real controller is in use. */
    static boolean visible(int mode, boolean controllerInUse) {
        return mode == ON || mode == AUTO && !controllerInUse;
    }
}
