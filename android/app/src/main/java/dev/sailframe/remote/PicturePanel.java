package dev.sailframe.remote;

import static android.view.ViewGroup.LayoutParams.*;
import static dev.sailframe.remote.Ui.*;

import android.graphics.Typeface;
import android.text.InputType;
import android.view.Gravity;
import android.view.View;
import android.view.inputmethod.EditorInfo;
import android.view.inputmethod.InputMethodManager;
import android.widget.*;
import java.util.Arrays;

/** The editable number is the single source of truth. Presets just fill it in. */
final class PicturePanel {
    private static final String[] QUALITY = {"流畅", "均衡", "高清"};
    private static final String[] PREFERENCES = {"流畅优先", "均衡", "清晰优先"};
    private final MainActivity app;
    private final Ui ui;
    private final LinearLayout body;
    private final RadioGroup quality, preferences, presets;
    private final EditText limit;
    private final TextView hint;
    private final boolean light;

    PicturePanel(MainActivity app, LinearLayout body, boolean light) {
        this.app = app;
        this.light = light;
        this.ui = app.ui;
        this.body = body;
        quality = choices("画质", QUALITY, app.prefs.quality());
        preferences = choices("适配偏好", PREFERENCES,
                VideoPreference.positionOf(app.prefs.videoPreference()));
        String[] rates =
                Arrays.stream(FrameLimit.PRESETS).mapToObj(String::valueOf).toArray(String[] ::new);
        presets = choices("帧率上限 (FPS)", rates, -1);
        limit = ui.edit("1–144", InputType.TYPE_CLASS_NUMBER, 8, 17);
        if (light) {
            limit.setTextColor(LIGHT_INK);
            limit.setHintTextColor(LIGHT_MUTED);
        }
        limit.setSelectAllOnFocus(true);
        limit.setGravity(Gravity.CENTER);
        limit.setContentDescription("自定义帧率，1 至 144 FPS");
        LinearLayout custom = ui.row();
        ui.grow(custom, ui.text("自定义帧率", 15, light ? LIGHT_INK : INK, false, !light), WRAP_CONTENT);
        ui.add(custom, light ? ui.lightField(limit) : ui.field(limit, 0, null), 104, 48, 4);
        ui.add(custom, ui.text("FPS", 14, light ? LIGHT_NOTE : NOTE, false, !light), WRAP_CONTENT, WRAP_CONTENT, 9);
        ui.add(body, custom, MATCH_PARENT, WRAP_CONTENT, 15);
        hint = ui.text("", 14, light ? LIGHT_NOTE : NOTE, false, !light);
        hint.setAccessibilityLiveRegion(View.ACCESSIBILITY_LIVE_REGION_POLITE);
        ui.add(body, hint, MATCH_PARENT, WRAP_CONTENT, 13);
        ui.add(body, light ? ui.lightButton("应用", this::apply) : ui.button("应用", false, this::apply),
                MATCH_PARENT, 52, 20);

        for (int i = 0; i < rates.length; i++) {
            String number = rates[i];
            presets.getChildAt(i).setOnClickListener(v -> {
                limit.setText(number);
                limit.clearFocus();
                app.getSystemService(InputMethodManager.class)
                        .hideSoftInputFromWindow(v.getWindowToken(), 0);
            });
        }
        Ui.onEdit(limit, this::preview);
        limit.setOnEditorActionListener((v, action, event) -> {
            if (action != EditorInfo.IME_ACTION_DONE) return false;
            apply();
            return true;
        });
        limit.setText(String.valueOf(app.prefs.fps()));
    }

    private void preview(CharSequence text) {
        if (limit.hasFocus()) limit.post(this::showFeedback);
        int cap = FrameLimit.read(text);
        int index = Arrays.binarySearch(FrameLimit.PRESETS, cap);
        if (index >= 0)
            presets.check(presets.getChildAt(index).getId());
        else
            presets.clearCheck();
        hint.setTextColor(RED);
        if (cap == 0) {
            hint.setText(R.string.invalid_rate);
            hint.setVisibility(View.VISIBLE);
        } else {
            hint.setVisibility(View.GONE);
        }
    }

    private void showFeedback() {
        var area = new android.graphics.Rect(0, 0, limit.getWidth(), ui.dp(175));
        limit.requestRectangleOnScreen(area, true);
    }

    private void apply() {
        int rate = FrameLimit.read(limit.getText());
        if (rate == 0) {
            limit.requestFocus();
            limit.selectAll();
            return;
        }
        int level = quality.indexOfChild(quality.findViewById(quality.getCheckedRadioButtonId()));
        int preferencePosition = preferences.indexOfChild(
                preferences.findViewById(preferences.getCheckedRadioButtonId()));
        app.applyPicture(level, rate, VideoPreference.valueAt(preferencePosition));
    }

    private RadioGroup choices(String title, String[] labels, int active) {
        ui.add(body, ui.text(title, 15, light ? LIGHT_INK : INK, true, !light), MATCH_PARENT, WRAP_CONTENT, 19);
        RadioGroup options = new RadioGroup(app);
        options.setOrientation(LinearLayout.HORIZONTAL);
        options.setBackground(light ? ui.tile(LIGHT_WASH, 13, 0) : ui.tile(0x58081c29, 13, 0x2ae6f2f8));
        int pad = ui.dp(4);
        options.setPadding(pad, pad, pad, pad);
        for (int i = 0; i < labels.length; i++) {
            RadioButton button = new RadioButton(app);
            button.setId(View.generateViewId());
            button.setButtonDrawable(null);
            button.setText(labels[i]);
            button.setTextSize(15);
            button.setTextColor(light ? LIGHT_NOTE : NOTE);
            button.setGravity(Gravity.CENTER);
            button.setPadding(0, 0, 0, 0);
            button.setBackground(null);
            options.addView(button, new RadioGroup.LayoutParams(0, MATCH_PARENT, 1));
        }
        options.setOnCheckedChangeListener((g, value) -> {
            for (int i = 0; i < labels.length; i++) {
                RadioButton button = (RadioButton) g.getChildAt(i);
                boolean chosen = button.getId() == value;
                button.setTextColor(chosen ? (light ? LIGHT_INK : INK) : (light ? LIGHT_NOTE : NOTE));
                button.setTypeface(chosen ? Typeface.DEFAULT_BOLD : Typeface.DEFAULT);
                button.setBackground(chosen
                        ? (light ? ui.tile(LIGHT_BG, 10, LIGHT_LINE) : ui.tile(0x28ffffff, 10, 0x52f6d99a))
                        : null);
            }
        });
        if (active >= 0) options.check(options.getChildAt(active).getId());
        ui.add(body, options, MATCH_PARENT, 51, 9);
        return options;
    }
}
