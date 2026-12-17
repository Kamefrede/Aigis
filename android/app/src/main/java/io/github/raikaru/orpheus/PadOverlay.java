package io.github.raikaru.orpheus;

import android.content.Context;
import android.app.Activity;
import android.graphics.Canvas;
import android.graphics.Paint;
import android.graphics.Path;
import android.graphics.Rect;
import android.graphics.RectF;
import android.graphics.Typeface;
import android.os.Build;
import android.util.Log;
import android.view.DisplayCutout;
import android.view.InputDevice;
import android.view.KeyEvent;
import android.view.MotionEvent;
import android.view.View;
import android.view.Gravity;
import android.view.ViewGroup;
import android.widget.Button;
import android.widget.CheckBox;
import android.widget.LinearLayout;
import android.widget.SeekBar;
import android.widget.TextView;
import android.view.WindowInsets;

import org.libsdl.app.SDLActivity;

import java.util.ArrayList;
import java.util.List;

/**
 * The virtual pad: one left control that is the d-pad or (switched by the pill beside SELECT) an analog stick, the four face buttons, L1/R1/L2/R2,
 * Start/Select and LAYOUT, drawn over the game surface. Geometry is PadLayout's; per-control position, size, opacity and visibility, and which of
 * d-pad and stick the left control is, are PadCustomization's (saved with the game's settings). Every
 * pill carries its label. Each button injects the Android key the port's keyboard binding for that PS2 button uses (src/platform/pad/pad_sdl.c
 * kKeys: arrows, Z X C V, Enter, Backspace, Q E, 1 3; LAYOUT is no key: Orpheus has no settings screen, so it opens the layout editor), through SDL's key entry
 * points, so those buttons need no code of their own on the native side. The stick is analog: the thumb's offset from its centre goes to
 * OrpheusActivity.nativeTouchStick, which pad_sdl.c merges into the game's left stick (dead zone, input.deadzone and all). Bluetooth and USB controllers
 * reach the game through SDL's gamepad support (pad_sdl.c) and hide this overlay.
 *
 * With LAYOUT hidden, two fingers held for a second on empty screen (neither on a visible control) still open the layout editor (watchTouches).
 */
final class PadOverlay extends View {
    private static final int UP = 0, DOWN = 1, LEFT = 2, RIGHT = 3, CROSS = 4, CIRCLE = 5, TRIANGLE = 6, SQUARE = 7;
    private static final int START = 8, SELECT = 9, L1 = 10, R1 = 11, L2 = 12, R2 = 13, MENU = 14, COUNT = 15;
    private static final int[] KEYS = {
        KeyEvent.KEYCODE_DPAD_UP, KeyEvent.KEYCODE_DPAD_DOWN, KeyEvent.KEYCODE_DPAD_LEFT, KeyEvent.KEYCODE_DPAD_RIGHT,
        KeyEvent.KEYCODE_Z, KeyEvent.KEYCODE_X, KeyEvent.KEYCODE_C, KeyEvent.KEYCODE_V,
        KeyEvent.KEYCODE_ENTER, KeyEvent.KEYCODE_DEL, KeyEvent.KEYCODE_Q, KeyEvent.KEYCODE_E, KeyEvent.KEYCODE_1, KeyEvent.KEYCODE_3,
        KeyEvent.KEYCODE_F1,
    };
    /** The pills' labels, indexed from START. */
    private static final String[] LABELS = { "START", "SELECT", "L1", "R1", "L2", "R2", "LAYOUT" };
    private static final String[] NAMES = {"Stick", "D-pad", "Cross", "Circle", "Triangle", "Square",
            "Start", "Select", "L1", "R1", "L2", "R2", "Layout", "Stick / D-pad switch"};
    /** A finger counts a little beyond a face button's circle, so the gaps between the four stay pressable. */
    private static final float FACE_SLOP = 1.08f;
    private static final long CHORD_MS = 1000;

    private final Paint fill = new Paint(Paint.ANTI_ALIAS_FLAG);
    private final Paint line = new Paint(Paint.ANTI_ALIAS_FLAG);
    private final Paint text = new Paint(Paint.ANTI_ALIAS_FLAG);
    private final RectF[] rect = new RectF[COUNT];
    private boolean[] down = new boolean[COUNT];
    /** The next button state while a touch event is processed (swapped with {@link #down}, so no event allocates). */
    private boolean[] now = new boolean[COUNT];
    /** Reused by onDraw: the d-pad wedges and the triangle glyph (no Path is allocated per frame). */
    private final Path wedge = new Path(), glyph = new Path();
    private float u, dpadX, dpadY, faceX, faceY, dpadR, faceR, faceOff;
    private PadCustomization custom = new PadCustomization();
    private final float[] baseX = new float[PadCustomization.COUNT], baseY = new float[PadCustomization.COUNT];
    private final float[] halfW = new float[PadCustomization.COUNT], halfH = new float[PadCustomization.COUNT];
    private float safeLeft, safeTop, safeWidth, safeHeight;
    private boolean editing, updatingSliders;
    private int selected = -1;
    private float dragX, dragY;
    private LinearLayout editor;
    private TextView selection;
    private SeekBar sizeSlider, opacitySlider, globalSlider;
    private CheckBox visibleBox, dpadBox, stickBox, configBox;
    private Button switchButton;

    private final RectF stickToggle = new RectF();
    private float stickR, stickIdleX, stickIdleY, stickBaseX, stickBaseY, stickKnobX, stickKnobY, sentX, sentY;
    private int stickId = -1;
    /** The stick state the last onDraw showed. */
    private int shownStick = -1;
    private boolean shownMode;
    private float shownBaseX, shownBaseY, shownKnobX, shownKnobY;
    /** Two fingers on empty screen for CHORD_MS open the layout editor, whether or not the LAYOUT pill is shown. */
    private boolean chordPending, chordFired;
    private final Runnable openConfig = () -> {
        chordPending = false;
        chordFired = true;
        if (editing) return;
        Log.i("orpheus", "pad: two fingers held on empty screen, opening the layout editor");
        startEditing();
    };
    private final int[] where = new int[2];

    /** `saved` is the layout already in the settings file (PadCustomization.fromIni), so the very first draw is the player's own, not the default. */
    PadOverlay(Context c, String saved) {
        super(c);
        custom = PadCustomization.parse(saved);
        line.setStyle(Paint.Style.STROKE);
        line.setColor(0xCCFFFFFF);
        fill.setStyle(Paint.Style.FILL);
        text.setTextAlign(Paint.Align.CENTER);
        text.setTypeface(Typeface.DEFAULT_BOLD);
        for (int i = 0; i < COUNT; i++) rect[i] = new RectF();
    }

    /** Whether a connected input device is a game controller (PadPolicy.isController: a face button and a stick or d-pad, not a sensor or a virtual device). */
    static boolean isController(InputDevice d) {
        if (d == null) return false;
        final boolean[] keys = d.hasKeys(KeyEvent.KEYCODE_BUTTON_A, KeyEvent.KEYCODE_BUTTON_B, KeyEvent.KEYCODE_BUTTON_X, KeyEvent.KEYCODE_BUTTON_Y,
                KeyEvent.KEYCODE_BUTTON_1, KeyEvent.KEYCODE_DPAD_UP);
        final boolean face = keys[0] || keys[1] || keys[2] || keys[3] || keys[4];
        final boolean stickOrDpad = keys[5] || d.getMotionRange(MotionEvent.AXIS_X, InputDevice.SOURCE_JOYSTICK) != null
                || d.getMotionRange(MotionEvent.AXIS_HAT_X, InputDevice.SOURCE_JOYSTICK) != null;
        return PadPolicy.isController(d.getName(), d.getSources(), d.isVirtual(), face, stickOrDpad);
    }
    /** One line per input device for the game's log: what the phone lists and which of them the pad takes for a controller. */
    static String describeDevices() {
        final StringBuilder out = new StringBuilder();
        for (int id : InputDevice.getDeviceIds()) {
            final InputDevice d = InputDevice.getDevice(id);
            if (d == null) continue;
            out.append("input device ").append(id).append(" \"").append(d.getName()).append("\" sources=0x").append(Integer.toHexString(d.getSources()))
               .append(d.isVirtual() ? " virtual" : "").append(" controller=").append(isController(d) ? 1 : 0).append('\n');
        }
        return out.toString();
    }
    static boolean hasGamepad() {
        for (int id : InputDevice.getDeviceIds()) if (isController(InputDevice.getDevice(id))) return true;
        return false;
    }
    /** Called when the layout editor opens or closes: the activity keeps the pad on screen while it is being edited, whatever the touch-controls setting. */
    Runnable editListener;
    boolean isEditing() { return editing; }
    static boolean hasKeyboard() {
        for (int id : InputDevice.getDeviceIds()) {
            final InputDevice d = InputDevice.getDevice(id);
            if (d == null || d.isVirtual()) continue;
            final int sources = d.getSources();
            final int type = d.getKeyboardType();
            final boolean controller =
                    (sources & InputDevice.SOURCE_GAMEPAD) == InputDevice.SOURCE_GAMEPAD ||
                    (sources & InputDevice.SOURCE_JOYSTICK) == InputDevice.SOURCE_JOYSTICK;
            if ((sources & InputDevice.SOURCE_KEYBOARD) == InputDevice.SOURCE_KEYBOARD &&
                    (type == InputDevice.KEYBOARD_TYPE_ALPHABETIC ||
                     (type == InputDevice.KEYBOARD_TYPE_NON_ALPHABETIC && !controller))) {
                return true;
            }
        }
        return false;
    }

    private boolean showDpad() { return drawn(PadCustomization.DPAD); }
    private boolean showStick() { return drawn(PadCustomization.STICK); }

    /** Whether a control is on the screen: hidden ones are not, except in the editor (ghosted, so they can be brought back); the left control is
     * the d-pad or the stick, not both; the switch between them only while both could be shown. */
    private boolean drawn(int id) {
        if (editing) {
            if (id == PadCustomization.STICK) return custom.stickMode;
            if (id == PadCustomization.DPAD) return !custom.stickMode;
            return true;
        }
        if (id == PadCustomization.STICK) return custom.stickActive();
        if (id == PadCustomization.DPAD) return custom.dpadActive();
        if (id == PadCustomization.TOGGLE) return custom.toggleUsable();
        return !custom.hidden[id];
    }

    @Override
    protected void onSizeChanged(int w, int h, int ow, int oh) {
        super.onSizeChanged(w, h, ow, oh);
        layoutPad(getRootWindowInsets());
    }

    @Override
    protected void onLayout(boolean changed, int left, int top, int right, int bottom) {
        super.onLayout(changed, left, top, right, bottom);
        layoutPad(getRootWindowInsets());
    }

    @Override
    public WindowInsets onApplyWindowInsets(WindowInsets insets) {
        final WindowInsets rootInsets = getRootWindowInsets();
        layoutPad(rootInsets != null ? rootInsets : insets);
        return super.onApplyWindowInsets(insets);
    }

    private void layoutPad(WindowInsets insets) {
        final int w = getWidth(), h = getHeight();
        if (w <= 0 || h <= 0) return;
        // Only a display cut-out is kept clear. The status and navigation bars are not: the game is immersive, so they are hidden or only slide over the
        // screen for a moment, yet some phones (the Realme 9 Pro of issue 16) still report them as insets, which pushed the whole pad away from the edges
        // and made it smaller. Controls may sit where a revealed bar would be, as in other emulators' pads; the back gesture is excluded for them.
        int left = 0, top = 0, right = 0, bottom = 0;
        if (insets != null && Build.VERSION.SDK_INT >= 28) {
            final DisplayCutout cutout = insets.getDisplayCutout();
            if (cutout != null) {
                left = cutout.getSafeInsetLeft();
                top = cutout.getSafeInsetTop();
                right = cutout.getSafeInsetRight();
                bottom = cutout.getSafeInsetBottom();
            }
        }
        final View root = getRootView();
        final int[] rootPos = new int[2], viewPos = new int[2];
        root.getLocationInWindow(rootPos);
        getLocationInWindow(viewPos);
        final PadLayout layout = new PadLayout(w, h, root.getWidth(), root.getHeight(),
                viewPos[0] - rootPos[0], viewPos[1] - rootPos[1], left, top, right, bottom, getResources().getDisplayMetrics().density);
        safeLeft = layout.left;
        safeTop = layout.top;
        safeWidth = layout.width;
        safeHeight = layout.height;
        u = layout.unit;
        dpadX = layout.dpadX;
        dpadY = layout.dpadY;
        faceX = layout.faceX;
        faceY = layout.faceY;
        dpadR = layout.dpadRadius;
        faceR = layout.faceRadius;
        faceOff = layout.faceOffset;
        stickR = dpadR;
        stickIdleX = dpadX;
        stickIdleY = dpadY;
        line.setStrokeWidth(Math.max(2f, u * 0.08f));
        text.setTextSize(0.46f * u);
        text.setShadowLayer(Math.max(2f, u * 0.1f), 0f, 0f, 0xFF000000); // legible over a bright picture where the pad overlays it
        for (int i = 0; i < PadCustomization.COUNT; i++) bounds(i, layout.cx[i], layout.cy[i], layout.halfW[i], layout.halfH[i]);
        for (int i = START; i < COUNT; i++) setRect(rect[i], PadCustomization.START + i - START);
        setRect(stickToggle, PadCustomization.TOGGLE);
        releaseStick();
        updateGestureExclusion();
        invalidate();
    }

    private void setRect(RectF r, int id) {
        r.set(baseX[id] - halfW[id], baseY[id] - halfH[id], baseX[id] + halfW[id], baseY[id] + halfH[id]);
    }

    /** The d-pad (or stick) and the face buttons sit on the screen's sides, where Android's back gesture starts: it must not take a thumb on them. */
    private void updateGestureExclusion() {
        if (Build.VERSION.SDK_INT < 29 || safeWidth <= 0) return;
        final List<Rect> keep = new ArrayList<>(2);
        final int left = showStick() ? PadCustomization.STICK : PadCustomization.DPAD;
        keep.add(boundsOf(left, left));
        keep.add(boundsOf(PadCustomization.CROSS, PadCustomization.SQUARE));
        setSystemGestureExclusionRects(keep);
    }

    private Rect boundsOf(int first, int last) {
        float l = Float.MAX_VALUE, t = Float.MAX_VALUE, r = -Float.MAX_VALUE, b = -Float.MAX_VALUE;
        for (int i = first; i <= last; i++) {
            final float s = actualScale(i), hw = halfW[i] * s, hh = halfH[i] * s;
            l = Math.min(l, cx(i) - hw); r = Math.max(r, cx(i) + hw);
            t = Math.min(t, cy(i) - hh); b = Math.max(b, cy(i) + hh);
        }
        return new Rect((int) l, (int) t, (int) Math.ceil(r), (int) Math.ceil(b));
    }

    @Override
    protected void onVisibilityChanged(View changed, int visibility) {
        super.onVisibilityChanged(changed, visibility);
        if (visibility != View.VISIBLE) { releaseStick(); cancelChord(); }
    }

    @Override
    protected void onDetachedFromWindow() {
        releaseStick();
        cancelChord();
        super.onDetachedFromWindow();
    }

    /** Buttons under one finger. */
    private int hit(float x, float y) {
        int mask = 0;
        if (showDpad() && !custom.hidden[PadCustomization.DPAD] && contains(PadCustomization.DPAD, x, y)) {
            float dx = localX(PadCustomization.DPAD, x) - dpadX, dy = localY(PadCustomization.DPAD, y) - dpadY;
            float d = (float) Math.hypot(dx, dy);
            if (d < dpadR && d > 0.3f * u) {
                if (dx < -0.4f * d) mask |= 1 << LEFT;
                if (dx > 0.4f * d) mask |= 1 << RIGHT;
                if (dy < -0.4f * d) mask |= 1 << UP;
                if (dy > 0.4f * d) mask |= 1 << DOWN;
            }
        }
        for (int i = CROSS; i <= SQUARE; i++)
            if (!custom.hidden[PadCustomization.CROSS + i - CROSS] && contains(PadCustomization.CROSS + i - CROSS, x, y)) mask |= 1 << i;
        for (int i = START; i < COUNT; i++) {
            if (!custom.hidden[PadCustomization.START + i - START] && contains(PadCustomization.START + i - START, x, y)) mask |= 1 << i;
        }
        return mask;
    }

    /** Sends the stick's offset (units of its travel, y down) once per change; the native side applies its dead zone. */
    private void sendStick(float x, float y) {
        if (x == sentX && y == sentY) return;
        sentX = x;
        sentY = y;
        OrpheusActivity.nativeTouchStick(x, y);
    }

    private void releaseStick() {
        stickId = -1;
        sendStick(0f, 0f);
    }

    private void moveStick(float x, float y) {
        float dx = x - stickBaseX, dy = y - stickBaseY;
        final float d = (float) Math.hypot(dx, dy);
        if (d > stickR) {
            dx *= stickR / d;
            dy *= stickR / d;
        }
        float knobTravel = Math.max(0f, stickR - .95f * u) / stickR;
        stickKnobX = stickBaseX + dx * knobTravel;
        stickKnobY = stickBaseY + dy * knobTravel;
        sendStick(dx / stickR, dy / stickR);
    }

    private void setStickMode(boolean on) {
        custom.stickMode = on;
        releaseStick();
        updateGestureExclusion();
        saveCustomization();
        invalidate();
    }

    private void bounds(int id, float x, float y, float w, float h) {
        baseX[id] = x; baseY[id] = y; halfW[id] = w; halfH[id] = h;
    }
    /** Where a control's customization lives: the stick follows the d-pad's place and size until it has been moved or resized itself. */
    private int src(int id) {
        return id == PadCustomization.STICK && custom.x[id] < 0 && custom.scale[id] == 1f ? PadCustomization.DPAD : id;
    }
    private float scaleOf(int id) { return custom.scale[src(id)]; }
    private float actualScale(int id) {
        float maxX = halfW[id] > 0 ? safeWidth / (2f * halfW[id]) : scaleOf(id);
        float maxY = halfH[id] > 0 ? safeHeight / (2f * halfH[id]) : scaleOf(id);
        return Math.max(.001f, Math.min(scaleOf(id), Math.min(maxX, maxY)));
    }
    private float cx(int id) {
        final int s = src(id);
        float x = custom.x[s] < 0 ? baseX[id] : safeLeft + custom.x[s] * safeWidth;
        return PadCustomization.clampCenter(x, halfW[id] * actualScale(id), safeLeft, safeWidth);
    }
    private float cy(int id) {
        final int s = src(id);
        float y = custom.y[s] < 0 ? baseY[id] : safeTop + custom.y[s] * safeHeight;
        return PadCustomization.clampCenter(y, halfH[id] * actualScale(id), safeTop, safeHeight);
    }
    private float localX(int id, float x) { return baseX[id] + (x - cx(id)) / actualScale(id); }
    private float localY(int id, float y) { return baseY[id] + (y - cy(id)) / actualScale(id); }
    private boolean contains(int id, float x, float y) {
        x = localX(id, x) - baseX[id]; y = localY(id, y) - baseY[id];
        if (id <= PadCustomization.SQUARE) {
            if (halfW[id] <= 0 || halfH[id] <= 0) return false;
            final float slop = id >= PadCustomization.CROSS ? FACE_SLOP : 1f;
            final float rx = halfW[id] * slop, ry = halfH[id] * slop;
            return x * x / (rx * rx) + y * y / (ry * ry) <= 1f;
        }
        float radius = Math.min(.4f * u, Math.min(halfW[id], halfH[id]));
        float dx = Math.max(0f, Math.abs(x) - (halfW[id] - radius));
        float dy = Math.max(0f, Math.abs(y) - (halfH[id] - radius));
        return Math.abs(x) <= halfW[id] && Math.abs(y) <= halfH[id] && dx * dx + dy * dy <= radius * radius;
    }
    private void beginControl(Canvas c, int id) {
        float scale = actualScale(id), alpha = custom.globalOpacity * custom.opacity[id];
        if (editing) alpha = custom.hidden[id] ? .25f : Math.max(.35f, alpha);
        if (alpha >= .996f) {
            // Opaque (the default): a layer would composite to the same pixels, but costs an offscreen render target per control per frame.
            c.save();
        } else {
            float extra = u * scale;
            c.saveLayerAlpha(cx(id) - halfW[id] * scale - extra, cy(id) - halfH[id] * scale - extra,
                    cx(id) + halfW[id] * scale + extra, cy(id) + halfH[id] * scale + extra, Math.round(255f * alpha));
        }
        c.translate(cx(id), cy(id)); c.scale(scale, scale); c.translate(-baseX[id], -baseY[id]);
    }
    private void endControl(Canvas c) { c.restore(); }
    private boolean moveOrResize(int id, float x, float y, float scale) {
        if (safeWidth <= 0 || safeHeight <= 0) return false;
        float oldX = custom.x[id], oldY = custom.y[id], oldScale = custom.scale[id];
        custom.scale[id] = scale;
        custom.x[id] = (PadCustomization.clampCenter(x, halfW[id] * scale, safeLeft, safeWidth) - safeLeft) / safeWidth;
        custom.y[id] = (PadCustomization.clampCenter(y, halfH[id] * scale, safeTop, safeHeight) - safeTop) / safeHeight;
        for (int i = 0; i < PadCustomization.COUNT; i++) {
            if (i == id || !drawn(i) || custom.hidden[i]) continue;
            float dx = Math.abs(cx(id) - cx(i)), dy = Math.abs(cy(id) - cy(i));
            float wx = halfW[id] * scale + halfW[i] * scaleOf(i);
            float hy = halfH[id] * scale + halfH[i] * scaleOf(i);
            boolean round = id <= PadCustomization.SQUARE && i <= PadCustomization.SQUARE;
            if (round ? dx * dx / (wx * wx) + dy * dy / (hy * hy) < 1f : dx < wx && dy < hy) {
                custom.x[id] = oldX; custom.y[id] = oldY; custom.scale[id] = oldScale; return false;
            }
        }
        invalidate(); return true;
    }
    void loadCustomization(String value) {
        custom = PadCustomization.parse(value);
        releaseStick();
        updateGestureExclusion();
        if (editing) updateSelection();
        invalidate();
    }
    private void saveCustomization() { OrpheusActivity.nativeSavePadLayout(custom.serialize()); }
    private SeekBar slider(LinearLayout panel, String label) {
        TextView title = new TextView(getContext()); title.setText(label); title.setTextColor(0xFF000000); panel.addView(title);
        SeekBar bar = new SeekBar(getContext()); bar.setMax(100); panel.addView(bar); return bar;
    }
    private void updateSelection() {
        updatingSliders = true;
        selection.setText(selected < 0 ? "Tap a control, then drag" : NAMES[selected] + (custom.hidden[selected] ? " (hidden)" : ""));
        sizeSlider.setEnabled(selected >= 0); opacitySlider.setEnabled(selected >= 0); visibleBox.setEnabled(selected >= 0);
        if (selected >= 0) {
            sizeSlider.setProgress(Math.round((scaleOf(selected) - .5f) * 100f / 1.5f));
            opacitySlider.setProgress(Math.round(custom.opacity[selected] * 100f));
            visibleBox.setChecked(!custom.hidden[selected]);
        } else {
            visibleBox.setChecked(true);
        }
        dpadBox.setChecked(!custom.hidden[PadCustomization.DPAD]);
        stickBox.setChecked(!custom.hidden[PadCustomization.STICK]);
        configBox.setChecked(!custom.hidden[PadCustomization.CONFIG]);
        switchButton.setText(custom.stickMode ? "Edit D-pad" : "Edit stick");
        globalSlider.setProgress(Math.round(custom.globalOpacity * 100f)); updatingSliders = false;
    }
    private CheckBox box(String label) {
        CheckBox b = new CheckBox(getContext()); b.setText(label); b.setTextColor(0xFF000000);
        b.setMinHeight((int) (48 * getResources().getDisplayMetrics().density)); return b;
    }
    private void setHidden(int id, boolean hide) {
        custom.hidden[id] = hide;
        updateGestureExclusion();
        saveCustomization(); updateSelection(); invalidate();
    }
    void startEditing() {
        if (editing) return;
        editing = true; selected = -1; releaseStick(); cancelChord();
        if (editListener != null) editListener.run();
        for (int i = 0; i < COUNT; i++) if (down[i]) { SDLActivity.onNativeKeyUp(KEYS[i]); down[i] = false; }
        final float density = getResources().getDisplayMetrics().density;
        editor = new LinearLayout(getContext()); editor.setOrientation(LinearLayout.VERTICAL);
        editor.setPadding(12, 8, 12, 8); editor.setBackgroundColor(0xEFFFFFFF);
        selection = new TextView(getContext()); selection.setTextColor(0xFF000000); editor.addView(selection);
        TextView hint = new TextView(getContext()); hint.setTextColor(0xFF444444);
        hint.setText("With LAYOUT hidden, hold two fingers on empty screen for a second to open this editor.");
        hint.setTextSize(12);
        editor.addView(hint);
        // two columns, so that the panel stays short enough for a phone held sideways: sliders on the left, what to show on the right
        LinearLayout columns = new LinearLayout(getContext());
        LinearLayout sliders = new LinearLayout(getContext()); sliders.setOrientation(LinearLayout.VERTICAL);
        LinearLayout shows = new LinearLayout(getContext()); shows.setOrientation(LinearLayout.VERTICAL);
        sizeSlider = slider(sliders, "Size"); opacitySlider = slider(sliders, "Control opacity");
        globalSlider = slider(sliders, "Global opacity");
        visibleBox = box("Show this control"); dpadBox = box("Show D-pad"); stickBox = box("Show stick"); configBox = box("Show LAYOUT");
        shows.addView(visibleBox); shows.addView(dpadBox); shows.addView(stickBox); shows.addView(configBox);
        columns.addView(sliders, new LinearLayout.LayoutParams(0, ViewGroup.LayoutParams.WRAP_CONTENT, 1f));
        columns.addView(shows, new LinearLayout.LayoutParams(0, ViewGroup.LayoutParams.WRAP_CONTENT, 1f));
        editor.addView(columns);
        visibleBox.setOnClickListener(v -> { if (selected >= 0) setHidden(selected, !visibleBox.isChecked()); });
        dpadBox.setOnClickListener(v -> setHidden(PadCustomization.DPAD, !dpadBox.isChecked()));
        stickBox.setOnClickListener(v -> setHidden(PadCustomization.STICK, !stickBox.isChecked()));
        configBox.setOnClickListener(v -> setHidden(PadCustomization.CONFIG, !configBox.isChecked()));
        SeekBar.OnSeekBarChangeListener listener = new SeekBar.OnSeekBarChangeListener() {
            public void onStartTrackingTouch(SeekBar bar) { }
            public void onStopTrackingTouch(SeekBar bar) { updateGestureExclusion(); saveCustomization(); updateSelection(); }
            public void onProgressChanged(SeekBar bar, int progress, boolean fromUser) {
                if (!fromUser || updatingSliders) return;
                if (bar == globalSlider) custom.globalOpacity = progress / 100f;
                else if (selected >= 0 && bar == opacitySlider) custom.opacity[selected] = progress / 100f;
                else if (selected >= 0 && bar == sizeSlider)
                    moveOrResize(selected, cx(selected), cy(selected), .5f + 1.5f * progress / 100f);
                invalidate();
            }
        };
        sizeSlider.setOnSeekBarChangeListener(listener); opacitySlider.setOnSeekBarChangeListener(listener);
        globalSlider.setOnSeekBarChangeListener(listener);
        LinearLayout buttons = new LinearLayout(getContext());
        switchButton = new Button(getContext());
        switchButton.setOnClickListener(v -> { selected = -1; custom.stickMode = !custom.stickMode; releaseStick(); updateSelection(); invalidate(); });
        Button reset = new Button(getContext()); reset.setText("Reset to default");
        reset.setOnClickListener(v -> { custom = new PadCustomization(); saveCustomization(); updateGestureExclusion(); updateSelection(); invalidate(); });
        Button done = new Button(getContext()); done.setText("Done");
        done.setOnClickListener(v -> {
            saveCustomization(); editing = false; ((ViewGroup) editor.getParent()).removeView(editor); editor = null;
            updateGestureExclusion(); invalidate();
            if (editListener != null) editListener.run();
        });
        buttons.addView(switchButton); buttons.addView(reset); buttons.addView(done); editor.addView(buttons);
        final int screenWidth = getResources().getDisplayMetrics().widthPixels;
        android.widget.FrameLayout.LayoutParams lp = new android.widget.FrameLayout.LayoutParams(
                Math.min((int) (520 * density), screenWidth * 4 / 5), ViewGroup.LayoutParams.WRAP_CONTENT, Gravity.TOP | Gravity.CENTER_HORIZONTAL);
        ((Activity)getContext()).addContentView(editor, lp); updateSelection(); invalidate();
    }

    private void cancelChord() {
        removeCallbacks(openConfig);
        chordPending = false;
    }

    private boolean onControl(float x, float y) {
        if (getVisibility() != View.VISIBLE) return false;
        return hit(x, y) != 0 || (showStick() && !custom.hidden[PadCustomization.STICK] && contains(PadCustomization.STICK, x, y)) ||
                (drawn(PadCustomization.TOGGLE) && contains(PadCustomization.TOGGLE, x, y));
    }

    /**
     * Called by the activity for every touch event before the views see it, and never consumes one: two fingers that stay on empty screen (no visible control
     * under either) for a second open the layout editor, so that hiding the LAYOUT pill cannot lock the player out of it.
     */
    void watchTouches(MotionEvent e) {
        final int action = e.getActionMasked();
        // Hidden pad (the touch-controls setting, or a controller in use): the whole screen is empty, so two fingers still open the settings.
        if (editing || action == MotionEvent.ACTION_CANCEL || action == MotionEvent.ACTION_UP) {
            cancelChord();
            if (action == MotionEvent.ACTION_UP || action == MotionEvent.ACTION_CANCEL) chordFired = false;
            return;
        }
        getLocationInWindow(where);
        final int skip = action == MotionEvent.ACTION_POINTER_UP ? e.getActionIndex() : -1;
        int empty = 0;
        for (int i = 0; i < e.getPointerCount(); i++) {
            if (i == skip || e.getPointerId(i) == stickId) continue;
            if (!onControl(e.getX(i) - where[0], e.getY(i) - where[1])) empty++;
        }
        if (empty >= 2) {
            if (!chordPending && !chordFired) {
                chordPending = true;
                Log.i("orpheus", "pad: two fingers on empty screen, the layout editor opens after " + CHORD_MS + " ms");
                postDelayed(openConfig, CHORD_MS);
            }
        } else {
            cancelChord();
        }
    }

    @Override
    public boolean onTouchEvent(MotionEvent e) {
        final int action = e.getActionMasked();
        final int index = e.getActionIndex();
        if (editing) {
            if (action == MotionEvent.ACTION_DOWN) {
                selected = -1;
                for (int i = PadCustomization.COUNT - 1; i >= 0; i--)
                    if (drawn(i) && contains(i, e.getX(), e.getY())) { selected = i; break; }
                if (selected >= 0) { dragX = e.getX() - cx(selected); dragY = e.getY() - cy(selected); }
                updateSelection(); invalidate();
            } else if (action == MotionEvent.ACTION_MOVE && selected >= 0) {
                moveOrResize(selected, e.getX() - dragX, e.getY() - dragY, scaleOf(selected));
            } else if (action == MotionEvent.ACTION_UP && selected >= 0) { updateGestureExclusion(); saveCustomization(); }
            return true;
        }
        final boolean pointerUp = action == MotionEvent.ACTION_POINTER_UP || action == MotionEvent.ACTION_UP;
        final int lifted = pointerUp ? index : -1;
        boolean claimed = false;
        boolean changed = false;
        if (action == MotionEvent.ACTION_DOWN || action == MotionEvent.ACTION_POINTER_DOWN) {
            final float x = e.getX(index), y = e.getY(index);
            if (drawn(PadCustomization.TOGGLE) && contains(PadCustomization.TOGGLE, x, y)) {
                setStickMode(!custom.stickMode);
                claimed = true;
            } else if (stickId < 0 && showStick() && contains(PadCustomization.STICK, x, y)) {
                stickId = e.getPointerId(index);
                stickBaseX = stickKnobX = stickIdleX;
                stickBaseY = stickKnobY = stickIdleY;
                claimed = true;
            }
        }
        if (stickId >= 0) {
            final int s = e.findPointerIndex(stickId);
            if (action == MotionEvent.ACTION_CANCEL || s < 0 || s == lifted) releaseStick();
            else moveStick(localX(PadCustomization.STICK, e.getX(s)), localY(PadCustomization.STICK, e.getY(s)));
        }
        int mask = 0;
        if (action != MotionEvent.ACTION_CANCEL) {
            for (int i = 0; i < e.getPointerCount(); i++) {
                if (i != lifted && e.getPointerId(i) != stickId) mask |= hit(e.getX(i), e.getY(i));
            }
        }
        for (int i = 0; i < COUNT; i++) {
            now[i] = (mask & (1 << i)) != 0;
            if (now[i] != down[i]) {
                changed = true;
                if (i == MENU) {
                    if (now[i]) post(this::startEditing); // no key: the layout editor
                } else if (now[i]) SDLActivity.onNativeKeyDown(KEYS[i]);
                else SDLActivity.onNativeKeyUp(KEYS[i]);
            }
        }
        final boolean[] swap = down;
        down = now;
        now = swap;
        // The view is redrawn only when what onDraw last showed differs from the state now (a thumb resting on or dragging inside a control sends MOVEs
        // at the input rate and most of them change nothing visible). Compared with the last drawn state, not the previous event, a slow drag still redraws.
        if (changed || shownStick != stickId || shownMode != custom.stickMode || Math.abs(shownBaseX - stickBaseX) > .5f || Math.abs(shownBaseY - stickBaseY) > .5f ||
                Math.abs(shownKnobX - stickKnobX) > .5f || Math.abs(shownKnobY - stickKnobY) > .5f) {
            invalidate();
        }
        return mask != 0 || claimed || stickId >= 0 || pointerUp;
    }

    private void button(Canvas c, float cx, float cy, float r, boolean on) {
        fill.setColor(on ? 0x99FFFFFF : 0x33000000);
        c.drawCircle(cx, cy, r, fill);
        c.drawCircle(cx, cy, r, line);
    }

    /** A labelled pill; the label goes dark while it is held so it stays readable on the lit fill. */
    private void pill(Canvas c, RectF r, String label, boolean on) {
        fill.setColor(on ? 0x99FFFFFF : 0x33000000);
        c.drawRoundRect(r, 0.4f * u, 0.4f * u, fill);
        c.drawRoundRect(r, 0.4f * u, 0.4f * u, line);
        text.setColor(on ? 0xFF000000 : 0xE6FFFFFF);
        text.setTextSize(0.46f * u);
        final Paint.FontMetrics m = text.getFontMetrics();
        c.drawText(label, r.centerX(), r.centerY() - (m.ascent + m.descent) / 2f, text);
    }

    private void drawStick(Canvas c) {
        final boolean active = stickId >= 0;
        final float bx = active ? stickBaseX : stickIdleX, by = active ? stickBaseY : stickIdleY;
        final float kx = active ? stickKnobX : stickIdleX, ky = active ? stickKnobY : stickIdleY;
        fill.setColor(0x22000000);
        c.drawCircle(bx, by, stickR, fill);
        c.drawCircle(bx, by, stickR, line);
        fill.setColor(active ? 0x99FFFFFF : 0x33000000);
        c.drawCircle(kx, ky, 0.95f * u, fill);
        c.drawCircle(kx, ky, 0.95f * u, line);
        if (!active) {
            text.setColor(0xB3FFFFFF);
            text.setTextSize(0.4f * u);
            final Paint.FontMetrics m = text.getFontMetrics();
            c.drawText("STICK", kx, ky - (m.ascent + m.descent) / 2f, text);
        }
    }

    @Override
    protected void onDraw(Canvas c) {
        shownStick = stickId; shownMode = custom.stickMode;
        shownBaseX = stickBaseX; shownBaseY = stickBaseY; shownKnobX = stickKnobX; shownKnobY = stickKnobY;
        if (showStick()) { beginControl(c, PadCustomization.STICK); drawStick(c); endControl(c); }
        if (showDpad()) {
            beginControl(c, PadCustomization.DPAD);
            // d-pad: a ring and four arrow wedges
            fill.setColor(0x22000000);
            c.drawCircle(dpadX, dpadY, dpadR, fill);
            c.drawCircle(dpadX, dpadY, dpadR, line);
            final int[] dir = {UP, DOWN, LEFT, RIGHT};
            final float[][] off = {{0, -1.65f}, {0, 1.65f}, {-1.65f, 0}, {1.65f, 0}};
            for (int i = 0; i < 4; i++) {
                final float cx = dpadX + off[i][0] * u, cy = dpadY + off[i][1] * u;
                fill.setColor(down[dir[i]] ? 0x99FFFFFF : 0x33000000);
                final Path p = wedge;
                p.rewind();
                final float s = 0.6f * u;
                if (i == 0) { p.moveTo(cx, cy - s); p.lineTo(cx - s, cy + s); p.lineTo(cx + s, cy + s); }
                else if (i == 1) { p.moveTo(cx, cy + s); p.lineTo(cx - s, cy - s); p.lineTo(cx + s, cy - s); }
                else if (i == 2) { p.moveTo(cx - s, cy); p.lineTo(cx + s, cy - s); p.lineTo(cx + s, cy + s); }
                else { p.moveTo(cx + s, cy); p.lineTo(cx - s, cy - s); p.lineTo(cx - s, cy + s); }
                p.close();
                c.drawPath(p, fill);
                c.drawPath(p, line);
            }
            endControl(c);
        }
        // face buttons: cross (bottom), circle (right), triangle (top), square (left)
        final float r = faceR, k = 0.42f * u, o = faceOff;
        if (drawn(PadCustomization.CROSS)) {
            beginControl(c, PadCustomization.CROSS);
            button(c, faceX, faceY + o, r, down[CROSS]);
            c.drawLine(faceX - k, faceY + o - k, faceX + k, faceY + o + k, line);
            c.drawLine(faceX - k, faceY + o + k, faceX + k, faceY + o - k, line);
            endControl(c);
        }
        if (drawn(PadCustomization.CIRCLE)) {
            beginControl(c, PadCustomization.CIRCLE);
            button(c, faceX + o, faceY, r, down[CIRCLE]);
            c.drawCircle(faceX + o, faceY, k, line);
            endControl(c);
        }
        if (drawn(PadCustomization.TRIANGLE)) {
            beginControl(c, PadCustomization.TRIANGLE);
            button(c, faceX, faceY - o, r, down[TRIANGLE]);
            final Path tri = glyph;
            tri.rewind();
            tri.moveTo(faceX, faceY - o - k); tri.lineTo(faceX - k, faceY - o + k * 0.8f); tri.lineTo(faceX + k, faceY - o + k * 0.8f); tri.close();
            c.drawPath(tri, line);
            endControl(c);
        }
        if (drawn(PadCustomization.SQUARE)) {
            beginControl(c, PadCustomization.SQUARE);
            button(c, faceX - o, faceY, r, down[SQUARE]);
            c.drawRect(faceX - o - k, faceY - k, faceX - o + k, faceY + k, line);
            endControl(c);
        }
        // shoulders, Start/Select and CONFIG
        for (int i = START; i < COUNT; i++) {
            if (!drawn(PadCustomization.START + i - START)) continue;
            beginControl(c, PadCustomization.START + i - START);
            pill(c, rect[i], LABELS[i - START], down[i]);
            endControl(c);
        }
        if (drawn(PadCustomization.TOGGLE)) {
            beginControl(c, PadCustomization.TOGGLE);
            pill(c, stickToggle, custom.stickMode ? "D-PAD" : "STICK", false);
            endControl(c);
        }
    }
}
