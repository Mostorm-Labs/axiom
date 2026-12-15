package dev.mostorm.axiom.inksoak;

import android.app.Activity;
import android.content.Intent;
import android.graphics.Bitmap;
import android.graphics.Color;
import android.graphics.Rect;
import android.os.Build;
import android.os.Bundle;
import android.os.Debug;
import android.os.Handler;
import android.os.Looper;
import android.os.Process;
import android.os.SystemClock;
import android.util.Log;
import android.view.InputDevice;
import android.view.MotionEvent;
import android.view.PixelCopy;
import android.view.WindowManager;

import dev.mostorm.axiom.AxiomAndroidSession;
import dev.mostorm.axiom.AxiomCanvasView;

import java.io.File;
import java.io.FileOutputStream;
import java.nio.charset.StandardCharsets;
import java.util.Arrays;
import org.json.JSONArray;
import org.json.JSONObject;

/** Standalone AAR consumer. Inject only into this view. Never request region takeover. */
public final class SoakActivity extends Activity {
    private static final String TAG = "AxiomSoak";
    private final Handler ui = new Handler(Looper.getMainLooper());
    private AxiomAndroidSession session;
    private AutoCloseable previewWatch;
    private int sessionEpoch, recoveries;

    private void watchPreview() {
        final int epoch = sessionEpoch;
        previewWatch = session.subscribeInkPreview(value -> {
            try {
                check(epoch == sessionEpoch && previewWatch != null, "expired preview callback");
                int count = value.getInt("recoveryCount");
                check(count >= recoveries, "same-session recovery counter regressed");
                recoveries = count;
                emit("inkStatus", "epoch", epoch, "status", value.getString("status"),
                        "enabled", value.getJSONObject("settings").getBoolean("enabled"),
                        "reason", value.get("reason"), "recoveryCount", count);
            } catch (Exception | AssertionError error) {
                fail(error);
            }
        });
    }

    private void unwatchPreview() throws Exception {
        if (previewWatch != null) previewWatch.close();
        previewWatch = null;
    }
    private AxiomCanvasView view;
    private FileOutputStream log;
    private boolean driver, stopped, background, paused;
    private String[] phases;
    private String phase = "startup", action, preview;
    private int backgroundCycle, cycleMs, seconds, index, iteration, before, expected, revisionRound, revisionMarker;
    private long started, down, up, commitMs, presentedMs;
    private boolean probe, concurrent;
    private String camera, generation;
    private JSONObject reattachState;
    private long nextSample;

    // Only a detached SDK handle and the interrupted test step cross Activity recreation.
    // No Activity, view, callback or private runtime object is retained.
    private static final class Continuation {
        final AxiomAndroidSession session;
        final JSONObject state;
        final int index, iteration, revisionRound, revisionMarker, before, epoch, recoveries;
        final long started, nextSample, commitMs, presentedMs;
        Continuation(SoakActivity source) {
            session = source.session;
            epoch = source.sessionEpoch;
            recoveries = source.recoveries;
            state = source.reattachState;
            index = source.index;
            iteration = source.iteration;
            before = source.before;
            revisionRound = source.revisionRound;
            revisionMarker = source.revisionMarker;
            started = source.started;
            nextSample = source.nextSample;
            commitMs = source.commitMs;
            presentedMs = source.presentedMs;
        }
    }
    private boolean recreating;

    @Override public Object onRetainNonConfigurationInstance() {
        if (!recreating) return null;
        Continuation next = new Continuation(this);
        session = null;
        stopped = true;
        return next;
    }

    private interface Step { void run() throws Exception; }
    private static long now() { return SystemClock.uptimeMillis(); }
    private long elapsed() { return now() - started; }
    private static void check(boolean yes, String why) {
        if (!yes) throw new AssertionError(why);
    }

    private void later(long delay, Step step) {
        ui.postDelayed(() -> {
            if (stopped) return;
            try { step.run(); } catch (Throwable e) { fail(e); }
        }, delay);
    }

    private void emit(String kind, Object... fields) throws Exception {
        JSONObject e = new JSONObject().put("kind", kind).put("t", elapsed()).put("phase", phase);
        for (int i = 0; i < fields.length; i += 2) e.put((String) fields[i], fields[i + 1]);
        log.write((e + "\n").getBytes(StandardCharsets.UTF_8));
    }

    private void fail(Throwable e) {
        if (stopped) return;
        stopped = true;
        Log.e(TAG, "Failure in " + phase, e);
        try { emit("error", "message", e.toString(), "action", action, "index", index); }
        catch (Throwable ignored) { Log.e(TAG, "Cannot write failure", ignored); }
        finish();
    }

    private JSONObject ask(JSONObject command) throws Exception {
        JSONObject reply = new JSONObject(session.request(command.toString()));
        check(reply.getBoolean("ok"), reply.toString());
        return reply;
    }

    private JSONObject state() throws Exception {
        return ask(new JSONObject().put("command", "state")).getJSONObject("value");
    }

    private void control(String kind, Object... args) throws Exception {
        JSONObject c = new JSONObject().put("command", "control").put("kind", kind);
        for (int i = 0; i < args.length; i += 2) c.put((String) args[i], args[i + 1]);
        ask(c);
    }

    private String status() throws Exception { return session.readInkPreview().getString("status"); }

    @Override protected void onCreate(Bundle saved) {
        super.onCreate(saved);
        Continuation prior = (Continuation)getLastNonConfigurationInstance();
        started = now();
        getWindow().addFlags(WindowManager.LayoutParams.FLAG_KEEP_SCREEN_ON);
        later(0, () -> {
            String run = getIntent().getStringExtra("run");
            check(run != null && run.matches("[0-9a-f]{16}"), "invalid run id");
            File file = new File(getFilesDir(), run + ".jsonl");
            if (prior == null) check(file.createNewFile(), "run already exists");
            log = new FileOutputStream(file, prior != null);
            seconds = getIntent().getIntExtra("seconds", 600);
            check(seconds >= 10 && seconds <= 86400, "invalid duration");
            phases = getIntent().getStringExtra("phases").split(",");
            cycleMs = Math.min(seconds, 600) * 1000;
            driver = getIntent().getBooleanExtra("s65", true);
            if (prior == null) {
                open();
                return;
            }
            session = prior.session;
            sessionEpoch = prior.epoch;
            recoveries = prior.recoveries;
            reattachState = prior.state;
            index = prior.index;
            iteration = prior.iteration;
            started = prior.started;
            revisionRound = prior.revisionRound;
            revisionMarker = prior.revisionMarker;
            before = prior.before;
            expected = 1;
            phase = "lifecycle";
            action = "recreate";
            preview = "unchecked";
            commitMs = prior.commitMs;
            presentedMs = prior.presentedMs;
            watchPreview();
            later(Math.max(0, prior.nextSample-now()), this::sample);
            attach();
        });
    }

    private void open() throws Exception {
        session = AxiomAndroidSession.create();
        ++sessionEpoch;
        recoveries = 0;
        JSONObject defaults = session.readInkPreview().getJSONObject("settings");
        check(defaults.getBoolean("enabled") && defaults.getBoolean("roundSkiaPreview") && defaults.getString("refreshStrategy").equals("region")
                && defaults.getString("brushMode").equals("round") && defaults.getString("color").equals("brush")
                && defaults.getString("opacity").equals("brush") && defaults.getString("hideAfter").equals("presented")
                && defaults.getInt("showDelayMs") == 0 && defaults.getInt("hideDelayMs") == 0, defaults.toString());
        // Keep synthetic input on the app surface, even on an S65 with direct refresh.
        session.configureInkPreview(new JSONObject().put("refreshStrategy", "surface"));
        attach();
    }

    private void attach() {
        view = new AxiomCanvasView(this);
        setContentView(view);
        view.setSession(session);
        long deadline = now() + 12000;
        later(100, () -> ready(deadline));
    }

    private void ready(long deadline) throws Exception {
        String mode = status();
        JSONObject r = new JSONObject(session.request("{\"command\":\"state\"}"));
        check(r.getBoolean("ok") || "NOT_ATTACHED".equals(r.optString("code")), r.toString());
        if (!view.hasWindowFocus() || !r.getBoolean("ok") ||
                !r.getJSONObject("value").getJSONObject("surface").getBoolean("available") ||
                !mode.equals(driver ? "ready" : "unsupported")) {
            check(now() < deadline, "attachment timeout, status=" + mode + ", model=" + Build.MODEL);
            later(80, () -> ready(deadline));
            return;
        }
        if (reattachState != null) {
            JSONObject actual = state();
            for (String key : new String[]{"documentId","generation","objects","canUndo","camera"})
                check(actual.get(key).toString().equals(reattachState.get(key).toString()), "reattach changed " + key);
            reattachState = null;
            emit("lifecycle", "action", action, "status", mode);
            rollback();
            return;
        }
        JSONArray presets = ask(new JSONObject().put("command", "presets")).getJSONArray("value");
        for (int i = 0; i < presets.length(); ++i) {
            JSONObject preset = presets.getJSONObject(i);
            String id = preset.getString("profileId");
            if ("round-handdrawn".equals(id)) revisionRound = Math.max(revisionRound, preset.getInt("revision"));
            if ("marker-compact-v1".equals(id)) revisionMarker = Math.max(revisionMarker, preset.getInt("revision"));
        }
        check(revisionMarker > 0 && revisionRound > 0, "missing SDK brush presets");
        check(state().getInt("objects") == 0 && !state().getBoolean("canUndo"), "new session has history");
        if (phase.equals("startup")) {
            JSONObject version = ask(new JSONObject().put("command", "version"));
            started = now();
            emit("start", "sdk", version.getString("sdkVersion"), "revision", version.getString("sourceRevision"),
                "dirty", version.getBoolean("dirty"), "device", Build.MODEL, "product", Build.PRODUCT, "status", mode,
                "mode", driver ? "s65" : "fallback", "pixelPairs", true, "previewEvents", true, "pid", Process.myPid(), "seconds", seconds);
            sample();
        } else emit("lifecycle", "action", "reopen", "status", mode);
        watchPreview();
        later(40, this::next);
    }

    @Override protected void onPause() {
        if (background) paused = true;
        super.onPause();
    }

    @Override protected void onResume() {
        super.onResume();
        if (background && paused) {
            background = paused = false;
            long deadline = now() + 12000;
            later(100, () -> ready(deadline));
        }
    }

    private void sample() throws Exception {
        String[] threads = new File("/proc/self/task").list();
        String[] fds = new File("/proc/self/fd").list();
        Debug.MemoryInfo memory = new Debug.MemoryInfo();
        Debug.getMemoryInfo(memory);
        String graphics = memory.getMemoryStat("summary.graphics");
        emit("sample", "memoryKB", memory.getTotalPss(), "graphicsKB", graphics == null ? null : Long.parseLong(graphics),
            "threads", threads == null ? null : threads.length,
            "handles", fds == null ? null : fds.length, "cpuMs", Process.getElapsedCpuTime(), "status", session == null ? "closed" : status());
        nextSample = now()+5000;
        later(5000, this::sample);
    }

    private void closeSession() throws Exception {
        unwatchPreview();
        view.setSession(null);
        session.close();
        try { session.readInkPreview(); throw new AssertionError("closed session accepted"); }
        catch (IllegalStateException ok) { check("CLOSED".equals(ok.getMessage()), "expected closed session"); }
        session = null;
    }

    private void next() throws Exception {
        if (elapsed() >= seconds * 1000L) {
            check(state().getInt("activeContacts") == 0, "contacts left at finish");
            sample();
            closeSession();
            emit("finish", "operations", index);
            stopped = true;
            finish();
            return;
        }
        check(view.hasWindowFocus(), "focus lost during test");
        // Timings use monotonic uptime. Never change the device lock or screen timeout.

        String next = phases[(int) ((elapsed() % cycleMs) * phases.length / cycleMs)];
        if (!phase.equals(next)) {
            phase = next;
            iteration = 0;
            emit("phase", "name", phase);
        }
        action = phase;
        if (phase.equals("switch")) action = new String[]{"marker","off","cancel","eraser"}[iteration % 4];
        if (phase.equals("lifecycle")) action = new String[]{"reattach","reopen","background","recreate"}[iteration % 4];
        if (phase.equals("continuous")) action = new String[]{"curve","circle","zigzag"}[iteration % 3];
        if (phase.equals("short") && iteration%2==1) action = "tap";
        if (index == 0 || iteration % 9 == 8) action = "line";
        iteration++;
        String mode = status();
        if (driver && (mode.equals("unavailable") || mode.equals("starting"))) {
            emit("waiting", "status", mode);
            recover(now());
            return;
        }
        begin();
    }

    private void recover(long since) throws Exception {
        if ("ready".equals(status())) {
            emit("recovery", "ms", now()-since);
            begin();
            return;
        }
        check(now()-since <= 2000, "ink unavailable for over 2 seconds");
        later(40, () -> recover(since));
    }

    private void begin() throws Exception {
        boolean marker = action.equals("marker");
        if (action.equals("off")) session.configureInkPreview(new JSONObject().put("enabled", false));
        check(status().equals(!driver ? "unsupported" : action.equals("off") ? "disabled" : "ready"),
                "unexpected ink status " + status());
        control("tool", "value", 0);
        control("preset", "profileId", marker ? "marker-compact-v1" : "round-handdrawn",
            "revision", marker ? revisionMarker : revisionRound);
        int style = action.equals("style") ? iteration % 3 : 0;
        control("ink", "size", 8 + style*4, "opacity", 1 - style*0.2,
                "color", new JSONArray().put(style == 0 ? 1 : 0).put(style == 1 ? 1 : 0)
                            .put(style == 2 ? 1 : 0).put(1));
        JSONObject initial = state();
        before = initial.getInt("objects");
        generation = initial.getString("generation");
        camera = initial.getJSONObject("camera").toString();
        check(initial.getInt("activeContacts")==0, "contact leak");
        concurrent = action.equals("concurrent");
        probe = Arrays.asList("line","marker","off","style").contains(action);
        preview = "unchecked";
        expected = action.equals("cancel") ? 0 : concurrent ? 2 : 1;
        if (action.equals("navigation")) {
            down = now();
            motion(MotionEvent.ACTION_DOWN, 1, 0, true);
            motion(MotionEvent.ACTION_POINTER_DOWN | (1 << 8), 2, 0, true);
            later(20, () -> navigation(1));
        } else startPen();
    }

    private void navigation(int step) throws Exception {
        float t = step / 10f;
        motion(MotionEvent.ACTION_MOVE, 2, t, true);
        if (step < 10) { later(15, () -> navigation(step+1)); return; }
        motion(MotionEvent.ACTION_POINTER_UP | (1 << 8), 2, t, true);
        motion(MotionEvent.ACTION_UP, 1, t, true);
        later(90, () -> {
            JSONObject after = state();
            check(after.getInt("objects")==before && after.getInt("activeContacts")==0 &&
                  after.getString("generation").equals(generation), "pinch drew ink");
            check(!camera.equals(after.getJSONObject("camera").toString()), "pinch did not move camera");
            startPen();
        });
    }

    private void motion(int actionCode, int count, float t, boolean touch) {
        MotionEvent.PointerProperties[] pointers = new MotionEvent.PointerProperties[count];
        MotionEvent.PointerCoords[] coords = new MotionEvent.PointerCoords[count];
        for (int i = 0; i < count; ++i) {
            pointers[i] = new MotionEvent.PointerProperties();
            pointers[i].id = i;
            pointers[i].toolType = touch ? MotionEvent.TOOL_TYPE_FINGER : MotionEvent.TOOL_TYPE_STYLUS;
            MotionEvent.PointerCoords p = coords[i] = new MotionEvent.PointerCoords();
            float x = .2f + .6f*t, y = .5f;
            if (touch) {
                float tilt = (iteration % 2 == 0 ? 1 : -1) * t;
                x = .5f + (i==0 ? -1 : 1) * (.16f + .035f*tilt) + .04f*tilt;
                y += .04f*tilt;
            } else if (concurrent) y = .35f + .3f*i;
            else if (action.equals("curve")) y += .18f*(float)Math.sin(t*2*Math.PI);
            else if (action.equals("circle")) {
                x = .5f + .22f*(float)Math.cos(t*2*Math.PI);
                y += .22f*view.getWidth()/view.getHeight()*(float)Math.sin(t*2*Math.PI);
            } else if (action.equals("zigzag")) y += .15f*(Math.abs(t*8%2-1)*2-1);
            else if (action.equals("short")) x = .45f + .025f*t;
            else if (action.equals("tap")) x = .45f;
            p.x = view.getWidth()*x;
            p.y = view.getHeight()*y;
            p.pressure = .5f;
        }
        MotionEvent e = MotionEvent.obtain(down, now(), actionCode, count, pointers, coords, 0,0,1,1,0,0,
                touch ? InputDevice.SOURCE_TOUCHSCREEN : InputDevice.SOURCE_STYLUS,0);
        try { check(view.dispatchTouchEvent(e), "input rejected"); }
        finally { e.recycle(); }
    }

    private void startPen() {
        down = now();
        motion(MotionEvent.ACTION_DOWN, 1, 0, false);
        if (concurrent) motion(MotionEvent.ACTION_POINTER_DOWN | (1 << 8), 2, 0, false);
        if (action.equals("tap")) later(20, this::release);
        else later(12, () -> move(1, action.equals("short") ? 2 : 16));
    }

    private void move(int step, int total) throws Exception {
        motion(MotionEvent.ACTION_MOVE, concurrent ? 2 : 1, (float)step/total, false);
        if (step < total) later(12, () -> move(step+1,total));
        else if (probe) later(150, () -> pixel(false));
        else release();
    }

    private void pixel(boolean released) {
        // PixelCopy(window) sees the S65 texture separately from the EGL SurfaceViews.
        int[] xy = new int[2];
        view.getLocationInWindow(xy);
        int x = xy[0]+view.getWidth()/2, height = view.getHeight();
        Bitmap sample = Bitmap.createBitmap(1, height, Bitmap.Config.ARGB_8888);
        PixelCopy.request(getWindow(), new Rect(x,xy[1],x+1,xy[1]+height), sample, code -> later(0, () -> {
            check(code==PixelCopy.SUCCESS, "PixelCopy status " + code);
            int color = sample.getPixel(0,height/2);
            boolean wet = driver && !released && !action.equals("marker") && !action.equals("off");
            int style = action.equals("style") ? iteration%3 : 0;
            int alpha = wet ? (int)Math.round(255*(1-style*.2)) : 0;
            int width = 0;
            for (int i=0; i<height; i++) {
                if (Color.alpha(sample.getPixel(0,i)) > alpha/2) width++;
            }
            sample.recycle();
            double targetWidth = wet ? (8+4*style)*getResources().getDisplayMetrics().density
                    * new JSONObject(camera).getDouble("scale") : 0;
            emit("pixel","index",index+1,"action",action,"released",released,"width",width,
                 "expectedWidth",targetWidth,"alpha",Color.alpha(color),"expectedAlpha",alpha);
            check(wet ? Math.abs(width-targetWidth)<=3 : width==0, "overlay width " + width + " vs " + targetWidth);
            boolean brushColor = Math.abs(Color.red(color)-(style==0 ? 255 : 0))<15
                    && Math.abs(Color.green(color)-(style==1 ? 255 : 0))<15
                    && Math.abs(Color.blue(color)-(style==2 ? 255 : 0))<15;
            check(Math.abs(Color.alpha(color)-alpha)<=3 && (!wet || brushColor),
                    "overlay " + (released ? "after" : "during") + " stroke: " + Integer.toHexString(color));
            if (released) checked();
            else {
                preview = wet ? "seen" : "absent";
                release();
            }
        }), ui);
    }

    private void release() throws Exception {
        up = now();
        if (concurrent) motion(MotionEvent.ACTION_POINTER_UP | (1 << 8), 2, 1, false);
        motion(expected==0 ? MotionEvent.ACTION_CANCEL : MotionEvent.ACTION_UP,1,1,false);
        commitMs = -1;
        waitCommit();
    }

    private void waitCommit() throws Exception {
        JSONObject s = state();
        if (now()-up >= 3000) {
            throw new AssertionError("commit/presentation timeout after " + (now()-up) + " ms"
                    + " objects=" + s.getInt("objects") + "/" + (before+expected)
                    + " activeContacts=" + s.getInt("activeContacts")
                    + " generation=" + s.getString("generation")
                    + " presentedGeneration=" + s.getJSONObject("lastCommit").getString("presentedGeneration")
                    + " commitMs=" + commitMs + " camera=" + s.optJSONObject("camera")
                    + " surface=" + s.optJSONObject("surface"));
        }
        check(s.getInt("objects") <= before+expected, "duplicate stroke");
        if (s.getInt("objects")!=before+expected || s.getInt("activeContacts")!=0) {
            later(12, this::waitCommit);
            return;
        }
        if (commitMs<0) commitMs = now()-up;
        if (expected==0) check(generation.equals(s.getString("generation")), "cancel changed document");
        if (expected>0 && !s.getString("generation").equals(s.getJSONObject("lastCommit").getString("presentedGeneration"))) {
            later(12, this::waitCommit);
            return;
        }
        presentedMs = now()-up;
        if (probe) later(200, () -> pixel(true));
        else later(50, this::checked);
    }

    private void checked() throws Exception {
        check(state().getInt("objects")==before+expected, "late duplicate");
        if (action.equals("eraser")) {
            control("tool","value",2);
            control("eraser","mode",1,"diameter",24);
            down=now();
            motion(MotionEvent.ACTION_DOWN,1,.5f,false);
            motion(MotionEvent.ACTION_MOVE,1,.53f,false);
            motion(MotionEvent.ACTION_UP,1,.54f,false);
            later(120, () -> {
                check(state().getInt("objects")==before, "eraser missed");
                control("undo");
                check(state().getInt("objects")==before+1, "erase undo");
                control("tool","value",0);
                rollback();
            });
        } else if (action.equals("background")) {
            reattachState=state();
            int cycle = ++backgroundCycle;
            background=true;
            startActivity(new Intent(this, PauseActivity.class));
            // A timeout from an earlier cycle must not fail a later pause.
            later(12000, () -> check(cycle != backgroundCycle || !background, "failed to resume"));
        } else if (action.equals("recreate")) {
            reattachState = state();
            view.setSession(null);
            unwatchPreview();
            recreating = true;
            recreate();
        } else if (action.equals("reattach")) {
            reattachState=state();
            view.setSession(null);
            if (driver) check(status().equals("detached"), "view not detached");
            later(120,this::attach);
        } else rollback();
    }

    private void rollback() throws Exception {
        // Continuous mode retains successive strokes before clearing a bounded batch.
        int undo = expected;
        if (phase.equals("continuous")) undo = before + expected >= 16 ? before + expected : 0;
        for (int i=1;i<=undo;++i) {
            control("undo");
            check(state().getInt("objects")==before+expected-i,"undo count");
        }
        if (action.equals("history")) {
            control("redo");
            check(state().getInt("objects")==before+1, "redo count");
            control("undo");
            check(state().getInt("objects")==before, "restore count");
        }
        emit("op","action",action,"strokes",expected,"commitMs",commitMs,"presentMs",presentedMs,
                "preview",preview,"status",status(),"index",++index);
        if (action.equals("off")) session.configureInkPreview(new JSONObject().put("enabled",true));
        if (action.equals("navigation")) {
            JSONObject original = new JSONObject(camera);
            control("zoom", "x", 0, "y", 0, "scale", original.getDouble("scale"));
            JSONObject current = state().getJSONObject("camera");
            control("pan", "x", current.getDouble("x")-original.getDouble("x"),
                    "y", current.getDouble("y")-original.getDouble("y"));
            JSONObject restored = state().getJSONObject("camera");
            check(restored.getDouble("scale")==original.getDouble("scale") &&
                  Math.abs(restored.getDouble("x")-original.getDouble("x"))<0.001 &&
                  Math.abs(restored.getDouble("y")-original.getDouble("y"))<0.001,
                  "camera drift " + original + " -> " + restored);
        }
        if (action.equals("reopen")) {
            closeSession();
            later(400,this::open);
        } else later(action.equals("short") || action.equals("tap") ? 25 : 70,this::next);
    }

    @Override protected void onDestroy() {
        stopped=true;
        ui.removeCallbacksAndMessages(null);
        try {
            unwatchPreview();
            if (session != null) session.close();
            if (log != null) log.close();
        } catch (Exception error) { Log.e(TAG,"cleanup",error); }
        super.onDestroy();
    }
}
