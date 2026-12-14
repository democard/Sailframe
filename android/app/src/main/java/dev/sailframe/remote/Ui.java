package dev.sailframe.remote;

import static android.view.ViewGroup.LayoutParams.*;

import android.app.Activity;
import android.content.res.ColorStateList;
import android.graphics.Typeface;
import android.graphics.drawable.*;
import android.text.InputFilter;
import android.view.*;
import android.view.inputmethod.EditorInfo;
import android.view.inputmethod.InputMethodManager;
import android.widget.*;

final class Ui {
    static final int WHITE = 0xfffafbfd, WASH = 0x5c0a1826, LINE = 0x2ae6eff7,
                     INK = 0xfffafbfd, NOTE = 0xffbfd0df, MUTED = 0xff9bb1c4,
                     GLASS_TOP = 0x6c132638, GLASS_BOT = 0x860a1826, GLASS_RIM = 0x5ce8dfd2,
                     DIALOG_TOP = 0xf4122234, DIALOG_BOT = 0xf20a1522, DIALOG_RIM = 0x54dfecf7,
                     GOLD_TOP = 0xfffce6b8, GOLD_BOT = 0xfff0be78, GOLD_RIM = 0xfffff3d6,
                     GOLD_INK = 0xff132330,
                     LIGHT_BG = 0xffffffff, LIGHT_WASH = 0xfff3f3f3, LIGHT_LINE = 0xffdedede,
                     LIGHT_INK = 0xff202020, LIGHT_NOTE = 0xff606060, LIGHT_MUTED = 0xff757575,
                     SKY = 0xff56ccf2, AZURE = 0xff7aa7ff, SUN_GOLD = 0xfff5c982,
                     TERRACOTTA = 0xfff28b66, RED = 0xfff48a8a;
    final Activity context;

    Ui(Activity activity) {
        context = activity;
    }

    int dp(float size) {
        return Math.round(context.getResources().getDisplayMetrics().density * size);
    }

    private int px(int value) {
        return value < 0 ? value : dp(value);
    }

    GradientDrawable tile(int color, float radius, int border) {
        GradientDrawable g = new GradientDrawable();
        g.setCornerRadius(dp(radius));
        g.setColor(color);
        if (border != 0) g.setStroke(dp(1), border);
        return g;
    }

    GradientDrawable glassTile(int topColor, int bottomColor, float radius, int border) {
        GradientDrawable g = new GradientDrawable(
                GradientDrawable.Orientation.TL_BR, new int[] {topColor, bottomColor});
        g.setCornerRadius(dp(radius));
        if (border != 0) g.setStroke(dp(1), border);
        return g;
    }

    void tapDrawable(View v, String name, Drawable fill, int radius, int ripple, Runnable action) {
        v.setFocusable(true);
        if (name != null) v.setContentDescription(name);
        v.setBackground(new RippleDrawable(
                ColorStateList.valueOf(ripple), fill, tile(0xffffffff, radius, 0)));
        v.setOnClickListener(ignored -> action.run());
    }

    void lightTap(View v, String name, int color, int radius, Runnable action) {
        tapDrawable(v, name, tile(color, radius, 0), radius, color == LIGHT_INK ? 0x33ffffff : 0x18000000, action);
    }

    LinearLayout row() {
        LinearLayout v = new LinearLayout(context);
        v.setGravity(Gravity.CENTER_VERTICAL);
        v.setBaselineAligned(false);
        return v;
    }

    LinearLayout column() {
        LinearLayout v = new LinearLayout(context);
        v.setOrientation(LinearLayout.VERTICAL);
        return v;
    }

    void add(LinearLayout parent, View v, int w, int h, int before) {
        LinearLayout.LayoutParams lp = new LinearLayout.LayoutParams(px(w), px(h));
        if (parent.getOrientation() == LinearLayout.VERTICAL)
            lp.topMargin = dp(before);
        else
            lp.leftMargin = dp(before);
        parent.addView(v, lp);
    }

    void grow(LinearLayout row, View v, int h) {
        row.addView(v, new LinearLayout.LayoutParams(0, px(h), 1));
    }

    FrameLayout.LayoutParams at(int w, int h, int gravity, int x, int y) {
        FrameLayout.LayoutParams p = new FrameLayout.LayoutParams(px(w), px(h), gravity);
        p.leftMargin = dp(x);
        p.topMargin = dp(y);
        return p;
    }

    TextView text(String s, int size, int color, boolean bold) {
        return text(s, size, color, bold, color != GOLD_INK);
    }

    TextView text(String s, int size, int color, boolean bold, boolean shadow) {
        TextView v = new TextView(context);
        v.setTextSize(size);
        v.setTextColor(color);
        v.setText(s);
        v.setIncludeFontPadding(false);
        v.setGravity(Gravity.CENTER_VERTICAL);
        v.setTypeface(Typeface.create("sans-serif", bold ? Typeface.BOLD : Typeface.NORMAL));
        if (shadow) v.setShadowLayer(dp(3), 0, dp(1), 0xb005101a);
        return v;
    }

    void tap(View v, String name, int color, int radius, Runnable action) {
        tapDrawable(v, name, tile(color, radius, 0), radius, 0x28ffffff, action);
    }

    ImageView mark(int id, int tint, int inset) {
        ImageView im = new ImageView(context);
        im.setScaleType(ImageView.ScaleType.FIT_CENTER);
        int p = dp(inset);
        im.setPadding(p, p, p, p);
        im.setImageResource(id);
        if (tint != 0) im.setColorFilter(tint);
        return im;
    }

    ImageView icon(int id, String label, int tint, int fill, Runnable action) {
        ImageView im = mark(id, tint, 12);
        tap(im, label, fill, 14, action);
        return im;
    }

    LinearLayout button(String s, boolean arrow, Runnable click) {
        LinearLayout row = row();
        row.setGravity(Gravity.CENTER);
        add(row, text(s, 17, GOLD_INK, true), WRAP_CONTENT, WRAP_CONTENT, 0);
        if (arrow) add(row, mark(R.drawable.ic_arrow, GOLD_INK, 0), 21, 21, 12);
        tapDrawable(row, s, glassTile(GOLD_TOP, GOLD_BOT, 15, GOLD_RIM), 15, 0x22000000, click);
        return row;
    }

    EditText edit(String hint, int type, int length, int size) {
        EditText e = new EditText(context);
        e.setSingleLine(true);
        e.setInputType(type);
        e.setTextSize(size);
        e.setTextColor(INK);
        e.setHintTextColor(MUTED);
        e.setHint(hint);
        e.setTypeface(Typeface.DEFAULT);
        e.setImeOptions(EditorInfo.IME_ACTION_DONE | EditorInfo.IME_FLAG_NO_EXTRACT_UI
                | EditorInfo.IME_FLAG_NO_PERSONALIZED_LEARNING);
        e.setPadding(0, 0, 0, 0);
        e.setBackground(null);
        e.setFilters(new InputFilter[] {new InputFilter.LengthFilter(length)});
        e.setSaveEnabled(false);
        e.setImportantForAutofill(View.IMPORTANT_FOR_AUTOFILL_NO);
        e.setGravity(Gravity.CENTER_VERTICAL);
        e.setContentDescription(hint);
        return e;
    }

    static void onEdit(EditText field, java.util.function.Consumer<CharSequence> changed) {
        field.addTextChangedListener(new android.text.TextWatcher() {
            public void beforeTextChanged(CharSequence s, int start, int count, int after) {}
            public void afterTextChanged(android.text.Editable s) {}
            public void onTextChanged(CharSequence s, int start, int before, int count) {
                changed.accept(s);
            }
        });
    }

    // A tap is an explicit request, even if a physical keyboard already focused the editor.
    static void showKeyboard(EditText field) {
        if (!field.requestFocus()) return;
        field.post(() -> {
            if (!field.isAttachedToWindow() || !field.isFocused() || !field.hasWindowFocus()) return;
            field.getContext().getSystemService(InputMethodManager.class).showSoftInput(field, 0);
        });
    }

    LinearLayout field(EditText e, int glyph, View end) {
        LinearLayout f = row();
        f.setPadding(dp(16), 0, dp(end == null ? 16 : 5), 0);
        f.setBackground(tile(WASH, 14, 0x34e6eff7));
        e.setOnClickListener(v -> showKeyboard(e));
        f.setOnClickListener(v -> showKeyboard(e));
        e.setOnFocusChangeListener((v, focus) -> f.setBackground(
                tile(focus ? 0x7e0d2133 : WASH, 14, focus ? 0xb8f5c982 : 0x34e6eff7)));
        if (glyph != 0) {
            add(f, mark(glyph, NOTE, 0), 21, 21, 0);
            add(f, new Space(context), 13, 1, 0);
        }
        grow(f, e, MATCH_PARENT);
        if (end != null) add(f, end, 46, 46, 4);
        return f;
    }

    LinearLayout action(int glyph, String name, Runnable action) {
        LinearLayout row = row();
        add(row, mark(glyph, NOTE, 0), 20, 20, 4);
        add(row, new Space(context), 11, 1, 0);
        grow(row, text(name, 16, INK, false), WRAP_CONTENT);
        tap(row, name, 0, 12, action);
        return row;
    }

    ImageView lightIcon(int id, String label, int tint, int fill, Runnable action) {
        ImageView im = mark(id, tint, 12);
        lightTap(im, label, fill, 14, action);
        return im;
    }

    LinearLayout lightButton(String s, Runnable click) {
        LinearLayout row = row();
        row.setGravity(Gravity.CENTER);
        add(row, text(s, 17, LIGHT_BG, true, false), WRAP_CONTENT, WRAP_CONTENT, 0);
        lightTap(row, s, LIGHT_INK, 15, click);
        return row;
    }

    LinearLayout lightField(EditText e) {
        LinearLayout f = row();
        f.setPadding(dp(16), 0, dp(16), 0);
        f.setBackground(tile(LIGHT_BG, 14, LIGHT_LINE));
        e.setOnClickListener(v -> showKeyboard(e));
        f.setOnClickListener(v -> showKeyboard(e));
        e.setOnFocusChangeListener((v, focus) -> f.setBackground(tile(LIGHT_BG, 14, focus ? LIGHT_INK : LIGHT_LINE)));
        grow(f, e, MATCH_PARENT);
        return f;
    }

    LinearLayout lightAction(int glyph, String name, Runnable action) {
        LinearLayout row = row();
        add(row, mark(glyph, LIGHT_NOTE, 0), 20, 20, 4);
        add(row, new Space(context), 11, 1, 0);
        grow(row, text(name, 16, LIGHT_INK, false, false), WRAP_CONTENT);
        lightTap(row, name, 0, 12, action);
        return row;
    }

    LinearLayout lightLine(int glyph, String name, Runnable action) {
        LinearLayout row = lightAction(glyph, name, action);
        add(row, mark(R.drawable.ic_next, LIGHT_MUTED, 0), 16, 16, 6);
        return row;
    }

    LinearLayout line(int glyph, String name, Runnable action) {
        LinearLayout row = action(glyph, name, action);
        add(row, mark(R.drawable.ic_next, MUTED, 0), 16, 16, 6);
        return row;
    }
}
