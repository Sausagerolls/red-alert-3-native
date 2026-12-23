package io.github.sausagerolls.redalert3;

import android.app.Activity;
import android.content.Context;
import android.content.res.ColorStateList;
import android.graphics.*;
import android.graphics.drawable.RippleDrawable;
import android.graphics.drawable.GradientDrawable;
import android.os.*;
import android.text.InputType;
import android.view.*;
import android.view.inputmethod.*;
import android.widget.*;
import java.io.File;

/** The Android app: start screen, picture, buttons and keyboard. The game and the touch controls are in app.c. */
public class Game extends Activity implements SurfaceHolder.Callback, Choreographer.FrameCallback {
  static { System.loadLibrary("redalert3"); }
  static native boolean start(String exe, String folder, String dll, String home, int w, int h);
  static native void surface(Surface s);
  static native void active(boolean on);
  static native void layout(float x, float y, float w, float h, float left, float right, float row);
  static native void touch(int what, int n, float[] xy);
  static native int tick(float[] out);
  static native void raise(float by);
  static native void whole();
  static native void key(int code);
  static native void letter(int c);
  static native void cancel();

  static boolean started; static int gw, gh;
  FrameLayout all; Picture picture; LinearLayout bar, message; TextView text; View again; float dp; int battle = -1; boolean typing; float keyboard; final float[] view = new float[6]; float commander;

  @Override public void onCreate(Bundle b) {
    super.onCreate(b); dp = getResources().getDisplayMetrics().density; getWindow().addFlags(WindowManager.LayoutParams.FLAG_KEEP_SCREEN_ON); setVolumeControlStream(android.media.AudioManager.STREAM_MUSIC);
    all = new FrameLayout(this); all.setBackgroundColor(Color.BLACK); picture = new Picture(this); picture.getHolder().addCallback(this); all.addView(picture, new FrameLayout.LayoutParams(-1, -1, Gravity.CENTER));
    message = new LinearLayout(this); message.setOrientation(LinearLayout.VERTICAL); message.setGravity(Gravity.CENTER); int m = px(40); message.setPadding(m, m, m, m); message.setBackgroundColor(Color.BLACK); text = new TextView(this); text.setTextColor(Color.WHITE); text.setTextSize(16); message.addView(text);
    Button a = new Button(this); a.setText("Check again"); a.setOnClickListener(v -> begin()); again = a; LinearLayout.LayoutParams p = new LinearLayout.LayoutParams(-2, -2); p.topMargin = px(20); message.addView(a, p); all.addView(message, new FrameLayout.LayoutParams(-1, -1));
    bar = new LinearLayout(this); add(0, "Game menu, or back", v -> key(0x1b)); add(1, "Select all units", v -> key('Q')); add(2, "Go to base", v -> key('H')); add(3, "Cancel or deselect", v -> cancel()); add(4, "Keyboard", v -> keyboard(!typing)); bar.setVisibility(View.GONE); all.addView(bar, new FrameLayout.LayoutParams(-2, -2));
    setContentView(all); if (Build.VERSION.SDK_INT >= 30) getWindow().setDecorFitsSystemWindows(false); hideBars();
    all.setOnApplyWindowInsetsListener((v, in) -> { if (Build.VERSION.SDK_INT >= 30) { keyboard = in.getInsets(WindowInsets.Type.ime()).bottom / dp; typing = in.isVisible(WindowInsets.Type.ime()); lift(); } place(); return in; });
    all.addOnLayoutChangeListener((v, l, t, r, bt, ol, ot, or, ob) -> { if (r - l != or - ol || bt - t != ob - ot) { place(); if (!started && r > l) begin(); } });
    Choreographer.getInstance().postFrameCallback(this);
  }
  int px(float v) { return Math.round(v * dp); }
  void add(int icon, String label, View.OnClickListener l) { View v = new Icon(this, icon); v.setContentDescription(label); v.setOnClickListener(l); LinearLayout.LayoutParams p = new LinearLayout.LayoutParams(px(46), px(44)); if (icon > 0) p.leftMargin = px(6); bar.addView(v, p); }
  void hideBars() {
    if (Build.VERSION.SDK_INT >= 30) { WindowInsetsController c = getWindow().getInsetsController(); if (c != null) { c.hide(WindowInsets.Type.systemBars()); c.setSystemBarsBehavior(WindowInsetsController.BEHAVIOR_SHOW_TRANSIENT_BARS_BY_SWIPE); } }
    else getWindow().getDecorView().setSystemUiVisibility(View.SYSTEM_UI_FLAG_IMMERSIVE_STICKY | View.SYSTEM_UI_FLAG_FULLSCREEN | View.SYSTEM_UI_FLAG_HIDE_NAVIGATION | View.SYSTEM_UI_FLAG_LAYOUT_FULLSCREEN | View.SYSTEM_UI_FLAG_LAYOUT_HIDE_NAVIGATION | View.SYSTEM_UI_FLAG_LAYOUT_STABLE);
  }
  @Override public void onWindowFocusChanged(boolean on) { super.onWindowFocusChanged(on); if (on) hideBars(); }
  @Override protected void onResume() { super.onResume(); active(true); } @Override protected void onPause() { active(false); super.onPause(); }
  @Override protected void onDestroy() { super.onDestroy(); if (isFinishing()) android.os.Process.killProcess(android.os.Process.myPid()); }
  @Override public void onBackPressed() { if (picture.getVisibility() == View.VISIBLE && battle >= 0) key(0x1b); else super.onBackPressed(); }

  // ---- files. The same app is built for each of the two games; its resources name the game.
  String program; String word(String name) { return getString(getResources().getIdentifier(name, "string", Game.class.getPackage().getName())); }
  File gameFolder(File home) { File[] in = home.listFiles(); if (in != null) for (File f : in) if (new File(f, "Data/" + program).isFile()) return f; return new File(home, "Data/" + program).isFile() ? home : null; }
  void begin() {
    if (started) return; program = word("program"); int w = all.getWidth(), h = all.getHeight(); if (w < h) return; File[] homes = {getFilesDir(), getExternalFilesDir(null)}; File game = null, dll = null;
    for (File home : homes) { if (home == null) continue; if (game == null) game = gameFolder(home); File d = new File(home, "d3dx9_35.dll"); if (dll == null && d.isFile()) dll = d; } if (dll == null && game != null && new File(game, "d3dx9_35.dll").isFile()) dll = new File(game, "d3dx9_35.dll");
    if (game == null || dll == null) { text.setText(word("full_name") + " needs files from your own copy of the game, " + word("patch") + ".\n\nConnect this device to your computer and choose \u201cBuild and Install\u201d or \u201cCopy Files Only\u201d in Red Alert 3 Launcher.\n\n" + (game != null ? "\u2713" : "\u2022") + "  Your game folder\n" + (dll != null ? "\u2713" : "\u2022") + "  d3dx9_35.dll, from the DirectX files that came with your game"); again.setVisibility(View.VISIBLE); return; }
    gh = 768; gw = Math.max(1024, (int) (768L * w / h) & ~7); again.setVisibility(View.GONE); text.setText("Starting. The first start can take a minute."); picture.getHolder().setFixedSize(gw, gh);
    started = start(new File(game, "Data/" + program).getPath(), game.getPath(), dll.getPath(), getFilesDir().getPath(), gw, gh); if (!started) text.setText("The game could not start."); place();
  }

  // ---- layout, in dp
  void place() {
    float w = all.getWidth() / dp, h = all.getHeight() / dp; if (gw == 0 || w <= 0) return; float k = Math.min(w / gw, h / gh), left = 0, right = 0; WindowInsets in = all.getRootWindowInsets(); DisplayCutout c = in == null ? null : in.getDisplayCutout(); if (c != null) { left = c.getSafeInsetLeft() / dp; right = c.getSafeInsetRight() / dp; }
    left = Math.max(left, 12); right = Math.max(right, 12); FrameLayout.LayoutParams p = (FrameLayout.LayoutParams) picture.getLayoutParams(); int pw = px(gw * k), ph = px(gh * k); if (p.width != pw || p.height != ph) { p.width = pw; p.height = ph; picture.setLayoutParams(p); }
    layout((w - gw * k) / 2, (h - gh * k) / 2, gw * k, gh * k, left, right, 52); tick(view); boolean on = battle == 1; float s = view[4] * gh / 768 * k, bw = on ? 4 * 46 + 18 : 2 * 46 + 6, x = on && view[4] > 1.3f ? w - right - s * 112 - bw / 2 : left; if (on && view[4] <= 1.3f && view[5] > 0) x = Math.max(x, (w - gw * k) / 2 + view[5] * k + 8); // beside the co-commander's panel
    FrameLayout.LayoutParams q = (FrameLayout.LayoutParams) bar.getLayoutParams(); q.leftMargin = px(x); q.topMargin = px(on ? 4 : 8); bar.setLayoutParams(q); bar.setAlpha(on ? 1 : .6f);
  }
  void lift() { float h = all.getHeight() / dp, y = view[3]; raise(keyboard > 80 ? Math.max(0, Math.min(keyboard, Math.max(y, h * .5f) + 60 - (h - keyboard))) : 0); } // the text box stays in sight above the keyboard
  void keyboard(boolean on) { InputMethodManager m = (InputMethodManager) getSystemService(Context.INPUT_METHOD_SERVICE); if (on) { picture.requestFocus(); m.showSoftInput(picture, 0); } else m.hideSoftInputFromWindow(picture.getWindowToken(), 0); if (Build.VERSION.SDK_INT < 30) typing = on; if (!on) hideBars(); }

  @Override public void doFrame(long t) {
    Choreographer.getInstance().postFrameCallback(this); int f = tick(view); if (!started) return; int code = (f >> 8) - 1;
    if (code >= 0) { started = false; picture.setVisibility(View.GONE); bar.setVisibility(View.GONE); message.setVisibility(View.VISIBLE); again.setVisibility(View.GONE); text.setText("The game stopped with code " + code + ". Details are in the app's log.txt, which Red Alert 3 Launcher can show."); Choreographer.getInstance().removeFrameCallback(this); return; }
    if ((f & 1) != 0 && message.getVisibility() == View.VISIBLE) { message.setVisibility(View.GONE); bar.setVisibility(View.VISIBLE); }
    if ((f & 4) != 0) picture.performHapticFeedback(HapticFeedbackConstants.LONG_PRESS); if ((f & 8) != 0) keyboard(true); if ((f & 16) != 0 && typing) keyboard(false);
    if (view[5] != commander) { commander = view[5]; place(); } int b = (f >> 1) & 1; if (b != battle && (f & 1) != 0) { battle = b; for (int i = 1; i < 4; i++) bar.getChildAt(i).setVisibility(b == 1 ? View.VISIBLE : View.GONE); bar.getChildAt(4).setVisibility(b == 1 ? View.GONE : View.VISIBLE); if (b == 1) { whole(); if (typing) keyboard(false); } place(); }
    picture.setScaleX(view[0]); picture.setScaleY(view[0]); picture.setTranslationX(view[1] * dp); picture.setTranslationY(view[2] * dp);
  }
  @Override public void surfaceCreated(SurfaceHolder h) { surface(h.getSurface()); } @Override public void surfaceChanged(SurfaceHolder h, int f, int w, int ht) {} @Override public void surfaceDestroyed(SurfaceHolder h) { surface(null); }

  // ---- touches are taken from the whole screen, so that they do not move with the enlarged picture
  @Override public boolean dispatchTouchEvent(MotionEvent e) {
    if (e.getActionMasked() == MotionEvent.ACTION_DOWN) { mine = message.getVisibility() != View.VISIBLE && !over(bar, e); } if (!mine) return super.dispatchTouchEvent(e);
    int a = e.getActionMasked(), n = e.getPointerCount(), at = e.getActionIndex(), what = a == MotionEvent.ACTION_DOWN || a == MotionEvent.ACTION_POINTER_DOWN ? 0 : a == MotionEvent.ACTION_MOVE ? 1 : a == MotionEvent.ACTION_CANCEL ? 3 : a == MotionEvent.ACTION_UP || a == MotionEvent.ACTION_POINTER_UP ? 2 : -1; if (what < 0) return true;
    int keep = 0; float[] v = new float[2 + 2 * n]; v[0] = e.getX(at) / dp; v[1] = e.getY(at) / dp; for (int i = 0; i < n; i++) { if (what == 2 && i == at) continue; v[2 + 2 * keep] = e.getX(i) / dp; v[3 + 2 * keep] = e.getY(i) / dp; keep++; } touch(what, keep, v); return true;
  }
  boolean mine;
  boolean over(View v, MotionEvent e) { return v.getVisibility() == View.VISIBLE && e.getX() >= v.getLeft() && e.getX() < v.getRight() && e.getY() >= v.getTop() && e.getY() < v.getBottom(); }

  // ---- a keyboard or mouse attached to the device, and the keyboard on the screen
  static int windowsKey(int k) {
    if (k >= KeyEvent.KEYCODE_A && k <= KeyEvent.KEYCODE_Z) return 'A' + k - KeyEvent.KEYCODE_A; if (k >= KeyEvent.KEYCODE_0 && k <= KeyEvent.KEYCODE_9) return '0' + k - KeyEvent.KEYCODE_0; if (k >= KeyEvent.KEYCODE_F1 && k <= KeyEvent.KEYCODE_F12) return 0x70 + k - KeyEvent.KEYCODE_F1;
    switch (k) { case KeyEvent.KEYCODE_ENTER: return 0x0d; case KeyEvent.KEYCODE_ESCAPE: return 0x1b; case KeyEvent.KEYCODE_DEL: return 8; case KeyEvent.KEYCODE_FORWARD_DEL: return 0x2e; case KeyEvent.KEYCODE_SPACE: return 0x20; case KeyEvent.KEYCODE_TAB: return 9; case KeyEvent.KEYCODE_DPAD_LEFT: return 0x25; case KeyEvent.KEYCODE_DPAD_UP: return 0x26; case KeyEvent.KEYCODE_DPAD_RIGHT: return 0x27; case KeyEvent.KEYCODE_DPAD_DOWN: return 0x28; default: return 0; }
  }
  static void type(CharSequence s) { for (int i = 0; i < s.length(); i++) { char c = s.charAt(i); if (c == '\n') { key(0x0d); letter(13); } else letter(c); } }
  @Override public boolean dispatchKeyEvent(KeyEvent e) {
    int k = windowsKey(e.getKeyCode()); if (k == 0 || message.getVisibility() == View.VISIBLE) return super.dispatchKeyEvent(e); if (e.getAction() == KeyEvent.ACTION_DOWN) { key(k); int u = k == 8 ? 8 : k == 0x0d ? 13 : e.getUnicodeChar(); if (u != 0) letter(u); if (k == 0x0d && typing) keyboard(false); } return true;
  }
  class Picture extends SurfaceView {
    Picture(Context c) { super(c); setFocusable(true); setFocusableInTouchMode(true); }
    @Override public boolean onCheckIsTextEditor() { return true; }
    @Override public InputConnection onCreateInputConnection(EditorInfo i) {
      i.inputType = InputType.TYPE_CLASS_TEXT | InputType.TYPE_TEXT_VARIATION_VISIBLE_PASSWORD | InputType.TYPE_TEXT_FLAG_NO_SUGGESTIONS; i.imeOptions = EditorInfo.IME_ACTION_DONE | EditorInfo.IME_FLAG_NO_FULLSCREEN | EditorInfo.IME_FLAG_NO_EXTRACT_UI;
      return new BaseInputConnection(this, false) {
        String composing = "";
        @Override public boolean commitText(CharSequence s, int p) { back(composing.length()); composing = ""; type(s); return true; }
        @Override public boolean setComposingText(CharSequence s, int p) { back(composing.length()); composing = s.toString(); type(s); return true; }
        @Override public boolean finishComposingText() { composing = ""; return true; }
        @Override public boolean deleteSurroundingText(int a, int b) { back(a); return true; }
        @Override public boolean performEditorAction(int a) { type("\n"); keyboard(false); return true; }
        void back(int n) { for (int i = 0; i < n; i++) { Game.key(8); letter(8); } }
      };
    }
  }

  /** One round-cornered button with a drawn sign. */
  static class Icon extends View {
    final int sign; final Paint p = new Paint(Paint.ANTI_ALIAS_FLAG);
    Icon(Context c, int s) { super(c); sign = s; float d = c.getResources().getDisplayMetrics().density; GradientDrawable g = new GradientDrawable(); g.setColor(0xb80f0f0f); g.setCornerRadius(10 * d); g.setStroke(Math.round(d), 0x40ffffff); setBackground(new RippleDrawable(ColorStateList.valueOf(0x66ffffff), g, null)); }
    @Override protected void onDraw(Canvas c) {
      float u = getHeight() / 44f; c.translate(getWidth() / 2f, getHeight() / 2f); c.scale(u, u); p.setColor(Color.WHITE); p.setStrokeWidth(2.6f); p.setStrokeCap(Paint.Cap.ROUND); p.setStyle(Paint.Style.STROKE);
      if (sign == 0) for (int i = -1; i < 2; i++) c.drawLine(-9, 6 * i, 9, 6 * i, p);
      if (sign == 1) { p.setStyle(Paint.Style.FILL); for (int i = -1; i < 2; i++) { float x = 9 * i, y = i == 0 ? 1 : -1; c.drawCircle(x, y - 6, 3.4f, p); c.drawRoundRect(x - 4.3f, y - 1, x + 4.3f, y + 8, 4, 4, p); } }
      if (sign == 2) { p.setStyle(Paint.Style.FILL); Path h = new Path(); h.moveTo(0, -10); h.lineTo(11, 0); h.lineTo(7.5f, 0); h.lineTo(7.5f, 9); h.lineTo(2.5f, 9); h.lineTo(2.5f, 3); h.lineTo(-2.5f, 3); h.lineTo(-2.5f, 9); h.lineTo(-7.5f, 9); h.lineTo(-7.5f, 0); h.lineTo(-11, 0); h.close(); c.drawPath(h, p); }
      if (sign == 3) { c.drawLine(-7, -7, 7, 7, p); c.drawLine(-7, 7, 7, -7, p); }
      if (sign == 4) { p.setStrokeWidth(1.8f); c.drawRoundRect(-12, -8, 12, 8, 3, 3, p); for (int y = -1; y < 1; y++) for (int x = -2; x < 3; x++) c.drawPoint(x * 4, y * 4, p); c.drawLine(-5, 4, 5, 4, p); }
    }
  }
}
