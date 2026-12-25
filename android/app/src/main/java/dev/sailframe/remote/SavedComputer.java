package dev.sailframe.remote;

import static android.view.ViewGroup.LayoutParams.*;
import static dev.sailframe.remote.Ui.*;

import android.view.Gravity;
import android.widget.*;

/** One saved target. Only its public display ID belongs in the view. */
final class SavedComputer extends LinearLayout {
    private final LinearLayout card;
    private final TextView name;

    SavedComputer(Ui ui, Runnable connect, Runnable switchComputer) {
        super(ui.context);
        setOrientation(VERTICAL);
        setGravity(Gravity.CENTER_HORIZONTAL);

        card = ui.row();
        card.setPadding(ui.dp(20), ui.dp(21), ui.dp(18), ui.dp(21));
        ui.tapDrawable(card, null, ui.tile(0x7a1a1a3e, 20, 0x55d4a574), 20, 0x28ffffff, connect);
        ImageView computer = ui.mark(R.drawable.ic_monitor, WHITE, 13);
        computer.setBackground(ui.tile(0x28d4a574, 15, 0x48d4a574));
        ui.add(card, computer, 56, 56, 0);
        ui.add(card, new Space(ui.context), 16, 1, 0);

        LinearLayout details = ui.column();
        name = ui.text("", 24, INK, true);
        name.setLetterSpacing(.025f);
        ui.add(details, name, MATCH_PARENT, WRAP_CONTENT, 0);
        LinearLayout status = ui.row();
        ui.add(status, ui.mark(R.drawable.ic_lock, NOTE, 0), 16, 16, 0);
        ui.add(status, ui.text("已记住此电脑", 14, NOTE, false), WRAP_CONTENT, WRAP_CONTENT, 5);
        ui.add(details, status, MATCH_PARENT, WRAP_CONTENT, 6);
        ui.grow(card, details, WRAP_CONTENT);
        ui.add(card, ui.mark(R.drawable.ic_arrow, INK, 0), 24, 24, 4);
        ui.add(this, card, MATCH_PARENT, WRAP_CONTENT, 0);

        TextView other = ui.text("连接其他电脑", 15, INK, false);
        other.setPadding(ui.dp(16), 0, ui.dp(16), 0);
        ui.tap(other, null, 0, 12, switchComputer);
        ui.add(this, other, WRAP_CONTENT, 48, 14);
    }

    void display(String id) {
        name.setText(getContext().getString(R.string.device_number,
                id.substring(0, 3), id.substring(3, 6), id.substring(6)));
        card.setContentDescription("连接已保存的电脑 " + name.getText());
    }
}
