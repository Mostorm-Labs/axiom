package dev.mostorm.axiom.inkprobe;

import android.app.Activity;
import android.graphics.Bitmap;
import android.graphics.Color;
import android.os.Bundle;
import android.os.Handler;
import android.os.SystemClock;
import android.util.Log;
import android.view.InputDevice;
import android.view.MotionEvent;
import android.view.PixelCopy;
import dev.mostorm.axiom.AxiomAndroidSession;
import dev.mostorm.axiom.AxiomCanvasView;
import org.json.JSONObject;

/** External AAR consumer. Never loads React or requests a display takeover. */
public final class ProbeActivity extends Activity {
    private static final String TAG = "AxiomInkProbe";
    private final Handler ui = new Handler(android.os.Looper.getMainLooper());
    private AxiomCanvasView view;
    private AxiomAndroidSession session;
    private boolean expectDriver;
    private long down;
    private int step;
    private JSONObject latest;
    private AutoCloseable subscription;
    private int updates;
    private boolean unexpected;

    private interface Check { void run() throws Exception; }
    private void later(long ms, Check check) {
        ui.postDelayed(() -> {
            try { check.run(); }
            catch (Throwable error) {
                Log.e(TAG, "FAIL step=" + step, error);
                finish();
            }
        }, ms);
    }

    private static void require(boolean ok, String reason) {
        if (!ok) throw new AssertionError(reason);
    }

    private JSONObject request(String json) throws Exception {
        JSONObject reply = new JSONObject(session.request(json));
        require(reply.getBoolean("ok"), reply.toString());
        return reply.optJSONObject("value");
    }

    private void control(String fields) throws Exception {
        request("{\"command\":\"control\"," + fields + "}");
    }

    private int objects() throws Exception {
        return request("{\"command\":\"state\"}").getInt("objects");
    }

    @Override protected void onCreate(Bundle saved) {
        super.onCreate(saved);
        expectDriver = getIntent().getBooleanExtra("s65", false);
        view = new AxiomCanvasView(this);
        setContentView(view);
        later(0, () -> {
            try (AxiomAndroidSession off = AxiomAndroidSession.create("{\"androidInkPreview\":{\"enabled\":false}}")) {
                require(!off.readInkPreview().getJSONObject("settings").getBoolean("enabled"), "startup opt-out");
            }
            session = AxiomAndroidSession.create();
            JSONObject defaults = session.readInkPreview().getJSONObject("settings");
            require(defaults.getBoolean("enabled") && defaults.getBoolean("roundSkiaPreview") && defaults.getString("refreshStrategy").equals("region")
                    && defaults.getString("brushMode").equals("round") && defaults.getString("color").equals("brush")
                    && defaults.getString("opacity").equals("brush") && defaults.getString("hideAfter").equals("presented")
                    && defaults.getInt("showDelayMs") == 0 && defaults.getInt("hideDelayMs") == 0, defaults.toString());
            // Keep synthetic input on the app surface, even on an S65 with direct refresh.
            session.configureInkPreview(new JSONObject().put("refreshStrategy", "surface"));
            try {
                session.configureInkPreview(new JSONObject("{\"enabled\":false,\"showDelayMs\":1001}"));
                throw new AssertionError("invalid patch accepted");
            } catch (IllegalArgumentException expected) {
                require(session.readInkPreview().getJSONObject("settings").getBoolean("enabled"), "partial change");
            }
            session.subscribeInkPreview(value -> unexpected = true).close();
            session.subscribeInkPreview(value -> value.remove("settings"));
            subscription = session.subscribeInkPreview(value -> {
                if (!value.has("settings") || android.os.Looper.myLooper() != ui.getLooper()
                        || value.toString().equals(String.valueOf(latest)))
                    unexpected = true;
                latest = value;
                updates++;
            });
            require(latest == null, "callback must be deferred");
            view.setSession(session);
            awaitReady(100);
        });
    }

    private void awaitReady(int attempts) throws Exception {
        String status = session.readInkPreview().getString("status");
        JSONObject reply = new JSONObject(session.request("{\"command\":\"state\"}"));
        require(reply.getBoolean("ok") || "NOT_ATTACHED".equals(reply.optString("code")), reply.toString());
        if (latest == null || !latest.getString("status").equals(status) || !view.hasWindowFocus() || !reply.getBoolean("ok")
                || !reply.getJSONObject("value").getJSONObject("surface").getBoolean("available")
                || !status.equals(expectDriver ? "ready" : "unsupported")) {
            require(attempts > 0, "not ready " + status);
            later(80, () -> awaitReady(attempts - 1));
            return;
        }
        require(!unexpected && latest.getInt("recoveryCount") == 0 &&
                (expectDriver ? latest.isNull("reason") : "deviceUnsupported".equals(latest.getString("reason"))),
                "initial preview event " + latest);
        Log.i(TAG, "host=" + status + " size=" + view.getWidth() + "x" + view.getHeight());
        control("\"kind\":\"tool\",\"value\":0");
        stroke();
    }

    private void pen(int action, float x) {
        MotionEvent.PointerProperties pointer = new MotionEvent.PointerProperties();
        pointer.id = 0;
        pointer.toolType = MotionEvent.TOOL_TYPE_STYLUS;
        MotionEvent.PointerCoords coords = new MotionEvent.PointerCoords();
        coords.x = view.getWidth() * x;
        coords.y = view.getHeight() * 0.5f;
        coords.pressure = 0.5f;
        MotionEvent event = MotionEvent.obtain(down, SystemClock.uptimeMillis(), action, 1,
                new MotionEvent.PointerProperties[] {pointer}, new MotionEvent.PointerCoords[] {coords},
                0, 0, 1, 1, 0, 0, InputDevice.SOURCE_STYLUS, 0);
        try { require(view.dispatchTouchEvent(event), "motion rejected"); }
        finally { event.recycle(); }
    }

    private void stroke() throws Exception {
        if (step == 2) control("\"kind\":\"preset\",\"profileId\":\"marker-compact-v1\",\"revision\":4");
        else if (step != 1) control("\"kind\":\"preset\",\"profileId\":\"round-handdrawn\",\"revision\":6");
        if (step == 3) session.configureInkPreview(new JSONObject("{\"enabled\":false}"));
        if (step < 2) control("\"kind\":\"ink\"," + (step == 0
                ? "\"size\":12,\"color\":[1,0,0,0.5],\"opacity\":0.5"
                : "\"size\":24,\"color\":[0,0,1,1],\"opacity\":0.75"));
        require(objects() == 0, "unexpected history");
        down = SystemClock.uptimeMillis();
        pen(MotionEvent.ACTION_DOWN, 0.35f);
        later(30, () -> pen(MotionEvent.ACTION_MOVE, 0.5f));
        later(60, () -> pen(MotionEvent.ACTION_MOVE, 0.65f));
        later(350, this::measure);
    }

    private void measure() { sampleOverlay(false); }

    private void sampleOverlay(boolean released) {
        // PixelCopy of the window includes overlay textures and excludes the two EGL SurfaceViews.
        int[] pos = new int[2];
        view.getLocationInWindow(pos);
        int x = pos[0] + view.getWidth() / 2;
        int height = view.getHeight();
        Bitmap strip = Bitmap.createBitmap(1, height, Bitmap.Config.ARGB_8888);
        PixelCopy.request(getWindow(), new android.graphics.Rect(x, pos[1], x + 1, pos[1] + height), strip,
                result -> later(0, () -> {
                    require(result == PixelCopy.SUCCESS, "pixel copy " + result);
                    int argb = strip.getPixel(0, height / 2);
                    int alpha = expectDriver && step < 2 && !released ? (step == 0 ? 64 : 191) : 0;
                    int pixels = 0;
                    for (int y = 0; y < height; y++) {
                        if (Color.alpha(strip.getPixel(0, y)) > alpha / 2) pixels++;
                    }
                    strip.recycle();
                    Log.i(TAG, "step=" + step + " released=" + released + " pixels=" + pixels
                            + " overlay=" + Integer.toHexString(argb));
                    require(Math.abs(Color.alpha(argb) - alpha) <= 3, "overlay alpha");
                    if (alpha > 0) {
                        float expected = (step == 0 ? 12 : 24) * getResources().getDisplayMetrics().density;
                        require(Math.abs(pixels - expected) <= 3, "brush width " + expected);
                        require((step == 0 ? Color.red(argb) : Color.blue(argb)) > 240, "brush color");
                    } else require(pixels == 0, "unexpected preview");
                    if (released) finishStroke();
                    else {
                        pen(MotionEvent.ACTION_UP, 0.67f);
                        later(350, () -> sampleOverlay(true));
                    }
                }), ui);
    }

    private void finishStroke() throws Exception {
        require(objects() == 1, "stroke not committed exactly once");
        control("\"kind\":\"undo\"");
        require(objects() == 0, "undo");
        if (++step < 4) { stroke(); return; }
        require(!unexpected && !latest.getJSONObject("settings").getBoolean("enabled")
                && latest.getInt("recoveryCount") == 0, "opt-out event " + latest);
        Log.i(TAG, "ink events=" + updates + " final=" + latest);
        int count = updates;
        subscription.close();
        subscription.close();
        session.configureInkPreview(new JSONObject("{\"showDelayMs\":1}"));
        later(20, () -> {
            require(updates == count, "event after unsubscribe");
            session.subscribeInkPreview(value -> unexpected = true);
            view.setSession(null);
            session.close();
            later(20, () -> verifyClosed());
        });
    }

    private void verifyClosed() throws Exception {
        require(!unexpected, "unexpected callback");
        try { session.readInkPreview(); throw new AssertionError("closed session"); }
        catch (IllegalStateException expected) { require("CLOSED".equals(expected.getMessage()), "wrong error"); }
        Log.i(TAG, "PASS driver=" + expectDriver);
        finish();
    }

    @Override protected void onDestroy() {
        ui.removeCallbacksAndMessages(null);
        if (session != null) session.close();
        super.onDestroy();
    }
}
