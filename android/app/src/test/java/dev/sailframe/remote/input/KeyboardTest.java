package dev.sailframe.remote.input;

import static org.junit.Assert.assertEquals;
import static org.junit.Assert.assertFalse;
import static org.junit.Assert.assertTrue;

import android.view.KeyEvent;
import java.util.ArrayList;
import java.util.Comparator;
import java.util.List;
import org.junit.Test;

public final class KeyboardTest {
    private static final class FakeScheduler implements Keyboard.Scheduler {
        private static final class Scheduled {
            final long dueMs;
            final Runnable task;
            Scheduled(long dueMs, Runnable task) {
                this.dueMs = dueMs;
                this.task = task;
            }
        }

        private long now;
        private final List<Scheduled> queue = new ArrayList<>();

        @Override public void postDelayed(Runnable task, long delayMs) {
            queue.add(new Scheduled(now + delayMs, task));
        }

        @Override public void removeCallbacks(Runnable task) {
            queue.removeIf(item -> item.task == task);
        }

        @Override public long nowMs() {
            return now;
        }

        void advanceBy(long deltaMs) {
            long target = now + deltaMs;
            while (true) {
                queue.sort(Comparator.comparingLong(s -> s.dueMs));
                if (queue.isEmpty() || queue.get(0).dueMs > target) break;
                Scheduled next = queue.remove(0);
                now = next.dueMs;
                next.task.run();
            }
            now = target;
        }

        boolean hasPending() {
            return !queue.isEmpty();
        }
    }

    private static final class RecordingSink implements Controls.Sink {
        final List<String> events = new ArrayList<>();
        @Override public void key(int vk, boolean down) {
            events.add(vk + ":" + (down ? "D" : "U"));
        }
        @Override public void pointer(float x, float y, int flag, int wheel) {}
    }

    @Test
    public void syntheticRepeatFiresWhenOsOmitsRepeats() {
        FakeScheduler scheduler = new FakeScheduler();
        RecordingSink sink = new RecordingSink();
        Keyboard kb = new Keyboard(sink, () -> true, scheduler);

        kb.bind(1L, 0x08); // Backspace
        scheduler.advanceBy(Keyboard.REPEAT_DELAY_MS + Keyboard.REPEAT_INTERVAL_MS * 2);
        kb.handleEvent(1L, KeyEvent.ACTION_UP, 0, scheduler.nowMs(), false, null);

        assertEquals(List.of("8:D", "8:D", "8:D", "8:D", "8:U"), sink.events);
        assertFalse(scheduler.hasPending());
    }

    @Test
    public void osRepeatCancelsSyntheticWithoutDoubleFire() {
        FakeScheduler scheduler = new FakeScheduler();
        RecordingSink sink = new RecordingSink();
        Keyboard kb = new Keyboard(sink, () -> true, scheduler);

        kb.bind(2L, 0x41); // 'A'
        scheduler.advanceBy(Keyboard.REPEAT_DELAY_MS); // synthetic #1 fires at 400 ms
        scheduler.advanceBy(10); // OS repeat arrives 10 ms later -> deduplicated
        kb.handleEvent(2L, KeyEvent.ACTION_DOWN, 1, scheduler.nowMs(), false, null);
        assertFalse(scheduler.hasPending());
        scheduler.advanceBy(40);
        kb.handleEvent(2L, KeyEvent.ACTION_DOWN, 2, scheduler.nowMs(), false, null);
        kb.handleEvent(2L, KeyEvent.ACTION_UP, 0, scheduler.nowMs(), false, null);

        assertEquals(List.of("65:D", "65:D", "65:D", "65:U"), sink.events);
    }

    @Test
    public void modifierAndLockKeysNeverRepeat() {
        FakeScheduler scheduler = new FakeScheduler();
        RecordingSink sink = new RecordingSink();
        Keyboard kb = new Keyboard(sink, () -> true, scheduler);

        kb.bind(3L, 0x10); // Shift
        kb.bind(4L, 0x14); // CapsLock
        kb.bind(5L, 0x90); // NumLock
        assertFalse(scheduler.hasPending());
        scheduler.advanceBy(1000);
        assertEquals(List.of("16:D", "20:D", "144:D"), sink.events);
    }

    @Test
    public void modifierPlusRepeatableKeyRepeatsOnlyActionKey() {
        FakeScheduler scheduler = new FakeScheduler();
        RecordingSink sink = new RecordingSink();
        Keyboard kb = new Keyboard(sink, () -> true, scheduler);

        kb.bind(10L, WinKeys.CTRL);
        kb.bind(11L, 0x08); // Ctrl + Backspace
        scheduler.advanceBy(Keyboard.REPEAT_DELAY_MS + Keyboard.REPEAT_INTERVAL_MS);
        kb.handleEvent(11L, KeyEvent.ACTION_UP, 0, scheduler.nowMs(), false, null);
        kb.handleEvent(10L, KeyEvent.ACTION_UP, 0, scheduler.nowMs(), false, null);

        assertEquals(List.of("17:D", "8:D", "8:D", "8:D", "8:U", "17:U"), sink.events);
    }

    @Test
    public void ineligibleSessionReleasesAndStopsRepeat() {
        FakeScheduler scheduler = new FakeScheduler();
        RecordingSink sink = new RecordingSink();
        boolean[] allowed = {true};
        Keyboard kb = new Keyboard(sink, () -> allowed[0], scheduler);

        kb.bind(20L, 0x25); // Left Arrow
        assertTrue(scheduler.hasPending());
        allowed[0] = false;
        scheduler.advanceBy(Keyboard.REPEAT_DELAY_MS);

        assertEquals(List.of("37:D", "37:U"), sink.events);
        assertFalse(scheduler.hasPending());
    }
}
