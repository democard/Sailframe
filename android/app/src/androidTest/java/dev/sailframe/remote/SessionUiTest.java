package dev.sailframe.remote;

import static org.junit.Assert.*;
import static org.junit.Assume.assumeTrue;

import android.app.Instrumentation;
import android.content.Intent;
import android.os.SystemClock;
import android.view.*;
import android.view.inspector.WindowInspector;
import android.widget.*;
import androidx.test.filters.SdkSuppress;
import androidx.test.platform.app.InstrumentationRegistry;
import dev.sailframe.remote.engine.CursorImage;
import dev.sailframe.remote.engine.CursorImageTest;
import dev.sailframe.remote.engine.CursorState;
import java.util.ArrayList;
import org.json.JSONObject;
import org.junit.*;

/** Studio-only, with synthetic access and callbacks. Never connects to a remote desktop. */
public class SessionUiTest {
    private static final String ID = "000000001";
    private final Instrumentation runner = InstrumentationRegistry.getInstrumentation();
    private MainActivity activity;
    private ConnectionSettings prefs;
    private String original, saved;
    private int originalQuality, originalFps, originalPreference;
    private Session session;

    @Before public void launch() {
        assumeTrue(BuildConfig.APPLICATION_ID.endsWith(".studio"));
        Intent intent = new Intent(runner.getTargetContext(), MainActivity.class)
                .addFlags(Intent.FLAG_ACTIVITY_NEW_TASK);
        activity = (MainActivity) runner.startActivitySync(intent);
        prefs = activity.prefs;
        original = prefs.recent();
        saved = prefs.access(original);
        originalQuality = prefs.quality();
        originalFps = prefs.fps();
        originalPreference = prefs.videoPreference();
    }

    @After public void restore() {
        if (activity == null) return;
        runner.runOnMainSync(() -> {
            if (session != null) activity.end(session, "");
            prefs.picture(originalQuality, originalFps, originalPreference);
            if (original.isEmpty()) prefs.forgetRecent();
            else prefs.rememberConnection(original, saved);
            activity.finish();
        });
    }

    private static View find(View root, String label) {
        ArrayList<View> results = new ArrayList<>();
        root.findViewsWithText(results, label, View.FIND_VIEWS_WITH_TEXT |
                View.FIND_VIEWS_WITH_CONTENT_DESCRIPTION);
        for (View v : results) if (v.isShown()) return v;
        return null;
    }

    private static View named(View root, String label) {
        View view = find(root, label);
        assertNotNull("Missing control: " + label, view);
        return view;
    }

    @Test public void savedCardIsTheSingleShortcutAndRejectionRestoresTheForm() {
        runner.runOnMainSync(() -> {
            prefs.rememberConnection(ID, "synthetic-token");
            Home home = new Home(activity);
            activity.setContentView(home);
            assertTrue(named(home, "连接已保存的电脑 000 000 001").isClickable());
            named(home, "已记住此电脑");
            named(home, "服务器");
            named(home, "连接设置");
            assertNull(find(home, "直接连接"));
            assertNull(find(home, "重新输入密码"));
            assertNull(find(home, "私人服务器"));
            assertNull(find(home, "FPS"));
            assertTrue(named(home, "连接其他电脑").performClick());
            EditText target = (EditText) named(home, "输入 9 位设备 ID");
            assertEquals(0, target.length());
            assertNull(find(home, "FPS"));
            assertTrue(named(home, "返回已保存的电脑").performClick());
            assertEquals(ID, target.getText().toString());
            assertFalse(target.isShown());
            assertEquals("synthetic-token", prefs.access(ID));

            prefs.forgetAccess(ID);
            home.showConnection();
            assertTrue(target.isShown());
            assertEquals(ID, target.getText().toString());
            EditText password = (EditText) named(home, "输入电脑端密码");
            assertEquals(0, password.length());
            assertEquals("输入电脑端密码", password.getHint().toString());
        });
    }

    private void closePanel(String title) {
        runner.runOnMainSync(() -> assertTrue(named(window(title), "关闭").performClick()));
        awaitFocus(true);
    }

    private void back(boolean returningToVideo) {
        runner.sendKeyDownUpSync(KeyEvent.KEYCODE_BACK);
        awaitFocus(returningToVideo);
    }

    private void awaitFocus(boolean returningToVideo) {
        // Closing a dialog returns focus asynchronously, even after the main queue goes idle.
        for (int i = 0; i < 60; i++) {
            runner.waitForIdleSync();
            if (activity.hasWindowFocus() == returningToVideo) return;
            SystemClock.sleep(25);
        }
        fail("Input focus did not transfer");
    }

    private static void mouse(View root, int action, float x, float y) {
        long now = SystemClock.uptimeMillis();
        MotionEvent e = MotionEvent.obtain(now, now, action, x, y, 0);
        e.setSource(InputDevice.SOURCE_MOUSE);
        try {
            if (action == MotionEvent.ACTION_HOVER_MOVE) assertTrue(root.dispatchGenericMotionEvent(e));
            else assertTrue(root.dispatchTouchEvent(e));
        } finally {
            e.recycle();
        }
    }

    private static void checkTopEdge(Session session) {
        DesktopView desktop = (DesktopView) session.getChildAt(0);
        ImageView pointer = (ImageView) desktop.getChildAt(1);
        float center = desktop.getWidth() / 2f;
        for (int i = 1; i < session.getChildCount(); i++) {
            View child = session.getChildAt(i);
            if (child.isShown()) assertTrue("Unexpected overlay", child instanceof SessionOrb);
        }
        mouse(session, MotionEvent.ACTION_HOVER_MOVE, desktop.getLeft() + center, desktop.getTop() + 1);
        assertFalse(pointer.isShown());
        PointerIcon icon = desktop.getPointerIcon();
        assertNotNull(icon);
        assertNotEquals(PointerIcon.getSystemIcon(session.getContext(), PointerIcon.TYPE_NULL), icon);
        assertNotEquals(PointerIcon.getSystemIcon(session.getContext(), PointerIcon.TYPE_ARROW), icon);
        mouse(session, MotionEvent.ACTION_DOWN, desktop.getLeft() + center + 8, desktop.getTop() + 3);
        mouse(session, MotionEvent.ACTION_UP, desktop.getLeft() + center + 8, desktop.getTop() + 3);
        assertSame(icon, desktop.getPointerIcon());
    }

    private void openOrb() {
        runner.runOnMainSync(() -> {
            View orb = named(session, "远控菜单");
            float x = orb.getX() + orb.getWidth() / 2f;
            float y = orb.getY() + orb.getHeight() / 2f;
            mouse(session, MotionEvent.ACTION_DOWN, x, y);
            mouse(session, MotionEvent.ACTION_UP, x, y);
        });
        awaitPanel("画面设置");
    }

    private void awaitPanel(String title) {
        // The replacement dialog can be attached before WindowManager gives it focus.
        boolean[] ready = new boolean[1];
        for (int i = 0; i < 80; i++) {
            runner.waitForIdleSync();
            runner.runOnMainSync(() -> ready[0] = WindowInspector.getGlobalWindowViews().stream()
                    .anyMatch(v -> v.hasWindowFocus() && find(v, title) != null));
            if (ready[0]) return;
            SystemClock.sleep(25);
        }
        fail("Window did not take focus: " + title);
    }

    private void assertBesideOrb(View panel) {
        View orb = named(session, "远控菜单");
        int[] at = new int[2], box = new int[2];
        orb.getLocationOnScreen(at);
        panel.getLocationOnScreen(box);
        int gap = at[0] < session.getWidth() / 2 ? box[0] - at[0] - orb.getWidth()
                : at[0] - box[0] - panel.getWidth();
        assertTrue("Menu detached horizontally: " + gap, Math.abs(gap) < activity.ui.dp(35));
        int delta = Math.min(Math.abs(box[1] - at[1]),
                Math.abs(box[1] + panel.getHeight() - at[1] - orb.getHeight()));
        boolean spansOrb = box[1] <= at[1]
                && box[1] + panel.getHeight() >= at[1] + orb.getHeight();
        assertTrue("Menu detached vertically: " + delta,
                spansOrb || delta < activity.ui.dp(90));
        assertEquals(1f, orb.getAlpha(), .01f);
    }

    private static View window(String label) {
        return WindowInspector.getGlobalWindowViews().stream().filter(v -> find(v, label) != null)
                .findFirst().orElseThrow(() -> new AssertionError("Missing window: " + label));
    }

    @Test public void approvalPromptSurvivesSurfaceLossUntilHostInfo() {
        runner.runOnMainSync(() -> {
            session = new Session(activity, ID);
            activity.showSession(session);
            session.connected();
            session.approvalPending();
            session.surface(null, null);
            named(session, "请在电脑上允许本次连接");
            assertFalse(session.live());
            session.captureFpsSupported(true);
            session.platform("windows");
            named(session, "已连接，正在接收画面");
            assertFalse(session.live());
            session.videoApplied(2, 93, true);
            assertTrue(session.rateDetails().startsWith("采集上限 93 FPS"));
        });
    }

    @SdkSuppress(minSdkVersion = 29)
    @Test public void topEdgeRemainsInteractiveAndBackOpensLocalTools() throws Exception {
        CursorImage image = CursorImage.decode(CursorImageTest.sample()
                .put("hotspot_x", 0).put("hotspot_y", 0));
        assertNotNull(image);
        CursorState cursor = new CursorState(new JSONObject().put("render_mode", 1)
                .put("image_id", image.id));
        runner.runOnMainSync(() -> {
            prefs.forgetRecent();
            session = new Session(activity, ID);
            activity.showSession(session);
            session.input(activity.hasWindowFocus());
            session.connected();
            session.platform("windows");
            session.frame(1920, 1200);
            String diagnostic = session.fpsDiagnosticLine(72, 60);
            assertTrue(diagnostic.contains("stream_width=1920 stream_height=1200"));
            assertTrue(diagnostic.contains("pending_replaced_total=-1 submit_failed_total=-1"));
            session.presentationTotals(31, 2);
            assertTrue(session.fpsDiagnosticLine(72, 60)
                    .contains("pending_replaced_total=31 submit_failed_total=2"));
            assertFalse(session.live());
            assertEquals("", prefs.recent());
            session.presented();
            assertTrue(session.live());
            assertEquals(ID, prefs.recent());
            assertEquals("", prefs.access(ID));
            session.cursorImage(image);
            session.cursor(cursor);
        });
        runner.waitForIdleSync();
        runner.runOnMainSync(() -> {
            assertTrue(session.hasWindowFocus());
            DesktopView desktop = (DesktopView) session.getChildAt(0);
            assertEquals(PointerIcon.getSystemIcon(activity, PointerIcon.TYPE_ARROW),
                    desktop.getPointerIcon());
            checkTopEdge(session);
            View orb = named(session, "远控菜单");
            assertEquals(PointerIcon.getSystemIcon(activity, PointerIcon.TYPE_ARROW),
                    orb.getPointerIcon());
            assertEquals(activity.ui.dp(8), orb.getX(), 1);
            assertEquals(session.getHeight() - activity.ui.dp(8) - orb.getHeight(), orb.getY(), 1);
            assertEquals(.32f, orb.getAlpha(), .01f);
            mouse(session, MotionEvent.ACTION_HOVER_MOVE, orb.getX() + orb.getWidth() / 2f,
                    orb.getY() + orb.getHeight() / 2f);
            assertEquals(.32f, orb.getAlpha(), .01f);
        });
        openOrb();
        runner.runOnMainSync(() -> {
            View menu = window("画面设置");
            assertFalse(session.hasWindowFocus());
            assertBesideOrb(menu);
            named(menu, "断开连接");
            assertNull(find(menu, "发送文字"));
            assertNull(find(menu, "发送 Esc"));
            assertTrue(named(menu, "网络状态").performClick());
        });
        awaitPanel("网络状态");
        runner.runOnMainSync(() -> {
            View network = window("网络状态");
            assertBesideOrb(network);
            session.stats(72, 17, "直连", "HEVC");
            named(network, "17 ms");
            named(network, "72 FPS");
            named(network, "屏幕刷新率");
            named(network, Math.round(session.getDisplay().getMode().getRefreshRate()) + " Hz");
            named(network, "直连");
            named(network, "HEVC");
            named(network, "1920 × 1200");
            session.stats(60, 35, "中继", "HEVC");
            named(network, "35 ms");
            named(network, "中继");
            assertNull(find(network, "17 ms"));
        });
        closePanel("网络状态");
        runner.runOnMainSync(() -> {
            View orb = named(session, "远控菜单");
            assertEquals(.32f, orb.getAlpha(), .01f);
            float x = orb.getX() + orb.getWidth() / 2f;
            float y = orb.getY() + orb.getHeight() / 2f;
            mouse(session, MotionEvent.ACTION_DOWN, x, y);
            assertEquals(1f, orb.getAlpha(), .01f);
            mouse(session, MotionEvent.ACTION_MOVE, session.getWidth() - x, y / 2);
            mouse(session, MotionEvent.ACTION_UP, session.getWidth() - x, y / 2);
            assertEquals(.32f, orb.getAlpha(), .01f);
            assertTrue(orb.getX() > session.getWidth() / 2f);
            assertTrue(orb.getY() < y);
        });
        runner.runOnMainSync(() -> prefs.picture(2, 144, VideoPreference.DEFAULT));
        openOrb();
        runner.runOnMainSync(() -> assertTrue(named(window("画面设置"), "画面设置").performClick()));
        awaitPanel("画质与帧率");
        runner.runOnMainSync(() -> {
            View picture = window("画质与帧率");
            named(picture, "自定义帧率");
            named(picture, "流畅优先");
            named(picture, "均衡");
            named(picture, "清晰优先");
            assertBesideOrb(picture);
            named(picture, "清晰优先").performClick();
            named(picture, "应用").performClick();
            assertEquals(2, prefs.quality());
            assertEquals(144, prefs.fps());
            assertEquals(VideoPreference.MAINTAIN_RESOLUTION, prefs.videoPreference());
        });
        awaitFocus(true);
        openOrb();
        runner.runOnMainSync(() -> assertTrue(named(window("画面设置"), "断开连接").performClick()));
        awaitPanel("断开连接？");
        runner.runOnMainSync(() -> {
            View confirm = window("断开连接？");
            named(confirm, "电脑上的程序会继续运行");
            assertBesideOrb(confirm);
        });
        closePanel("断开连接？");
        back(false);
        awaitPanel("远控工具");
        runner.runOnMainSync(() -> {
            View tools = window("远控工具");
            named(tools, "电脑未提供原生触控");
            assertNull(find(tools, "发送文字"));
            session.nativeTouchSupported(true);
            session.textSupported(true);
            session.stats(60, 12, "直连", "");
            assertNull(find(tools, "电脑未提供原生触控"));
            named(tools, "12 ms");
            named(tools, "发送文字");
            named(tools, "发送 Esc");
            named(tools, "画质与帧率");
            named(tools, "断开连接");
            assertFalse(session.hasWindowFocus());
            assertEquals(PointerIcon.getSystemIcon(activity, PointerIcon.TYPE_ARROW),
                    session.getChildAt(0).getPointerIcon());
            assertEquals(PointerIcon.getSystemIcon(activity, PointerIcon.TYPE_ARROW),
                    tools.getPointerIcon());
        });
        back(true);
        runner.runOnMainSync(() -> {
            assertTrue(session.live());
            assertTrue(session.hasWindowFocus());
            checkTopEdge(session);
        });
    }
}
