package dev.sailframe.remote;

import static android.view.ViewGroup.LayoutParams.*;
import static dev.sailframe.remote.Ui.*;

import android.view.View;
import android.widget.LinearLayout;
import android.widget.Switch;
import java.util.function.Consumer;

/** Dedicated floating panel for independent controller and host audio toggles. */
final class SoundPanel {
    private final Switch controllerSwitch;
    private final Switch hostSwitch;
    private boolean syncing;

    SoundPanel(Ui ui, LinearLayout body, boolean controllerSoundOn, boolean hostSoundOn,
               Consumer<Boolean> onControllerSound, Consumer<Boolean> onHostSound) {
        controllerSwitch = toggleRow(ui, body, "控制端声音（平板）",
                "在平板上播放电脑传来的声音", controllerSoundOn, checked -> {
                    if (!syncing) onControllerSound.accept(checked);
                });

        View divider = new View(ui.context);
        divider.setBackgroundColor(LIGHT_LINE);
        ui.add(body, divider, MATCH_PARENT, 1, 10);

        hostSwitch = toggleRow(ui, body, "被控端声音（电脑）",
                "保持电脑扬声器出声；关闭即电脑静音", hostSoundOn, checked -> {
                    if (!syncing) onHostSound.accept(checked);
                });
    }

    void update(boolean controllerSoundOn, boolean hostSoundOn) {
        syncing = true;
        if (controllerSwitch.isChecked() != controllerSoundOn) {
            controllerSwitch.setChecked(controllerSoundOn);
        }
        if (hostSwitch.isChecked() != hostSoundOn) {
            hostSwitch.setChecked(hostSoundOn);
        }
        syncing = false;
    }

    private static Switch toggleRow(Ui ui, LinearLayout body, String title, String subtitle,
                                    boolean initial, Consumer<Boolean> onChange) {
        LinearLayout row = ui.row();
        row.setMinimumHeight(ui.dp(56));
        LinearLayout labels = ui.column();
        ui.add(labels, ui.text(title, 15, LIGHT_INK, true, false), MATCH_PARENT, WRAP_CONTENT, 0);
        ui.add(labels, ui.text(subtitle, 13, LIGHT_NOTE, false, false), MATCH_PARENT, WRAP_CONTENT, 4);
        ui.grow(row, labels, WRAP_CONTENT);
        Switch sw = new Switch(ui.context);
        sw.setChecked(initial);
        sw.setOnCheckedChangeListener((ignored, checked) -> onChange.accept(checked));
        ui.add(row, sw, WRAP_CONTENT, WRAP_CONTENT, 12);
        ui.add(body, row, MATCH_PARENT, WRAP_CONTENT, 8);
        return sw;
    }
}
