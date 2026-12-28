package dev.mostorm.axiom.verification;

import android.app.Activity;
import android.app.Instrumentation;
import android.content.Intent;
import android.os.Bundle;
import android.os.SystemClock;
import android.view.InputDevice;
import android.view.MotionEvent;
import android.view.View;
import android.view.ViewGroup;
import com.facebook.react.bridge.JavaOnlyArray;
import com.facebook.react.bridge.PromiseImpl;
import com.facebook.react.uimanager.ThemedReactContext;
import dev.mostorm.axiom.AxiomCanvasView;
import dev.mostorm.axiom.AxiomNativeModule;
import java.lang.reflect.Field;
import java.lang.reflect.Method;
import java.util.concurrent.CompletableFuture;
import java.util.concurrent.TimeUnit;
import org.json.JSONObject;

/** External-consumer regression through the real View/JNI/Runtime/GLES path.
 * Synthetic MotionEvents are supplemental evidence, never physical touch proof.
 * Reflection remains test-only; it adds no production SDK inspection API. */
public final class CanvasInputInstrumentation extends Instrumentation {
  private AxiomCanvasView canvas;
  private AxiomNativeModule module;
  private Method call;
  private String token;
  private boolean verifyInkPreview;
  private boolean requireSurfacePreview;

  @Override public void onCreate(Bundle arguments) {
    super.onCreate(arguments);
    verifyInkPreview = "true".equals(arguments.getString("androidInkPreview"));
    requireSurfacePreview = "true".equals(arguments.getString("requireSurfacePreview"));
    start();
  }
  private static View find(View view) {
    // The Demo attaches its staging board while it is still hidden. Test the
    // visible board after its startup defaults have finished applying.
    if (!view.isShown() || view.getAlpha() == 0f) return null;
    if(view instanceof AxiomCanvasView)return view;
    if(view instanceof ViewGroup) {
      ViewGroup group=(ViewGroup)view;
      for(int i=0;i<group.getChildCount();++i) {
        View result=find(group.getChildAt(i));if(result!=null)return result;
      }
    }
    return null;
  }
  private JSONObject request(String json) {
    JSONObject reply = rawRequest(json);
    if (!reply.optBoolean("ok")) throw new AssertionError(json + " -> " + reply);
    return reply;
  }
  private JSONObject rawRequest(String json) {
    JSONObject[] result={null};Throwable[] failure={null};
    runOnMainSync(()->{
      try {
        result[0]=new JSONObject((String)call.invoke(module,token,json,new byte[0]));
      }catch(Throwable ex){failure[0]=ex;}
    });
    if(failure[0]!=null)throw new AssertionError(failure[0]);
    return result[0];
  }
  private JSONObject state() throws Exception { return request("{\"command\":\"state\"}").getJSONObject("value"); }

  private int skiaHold() throws Exception {
    return request("{\"command\":\"diagnostics\",\"action\":\"readInkPreviewHoldMs\"}").getInt("value");
  }

  private void setSkiaHold(int ms) throws Exception {
    JSONObject reply = request("{\"command\":\"diagnostics\",\"action\":\"setInkPreviewHoldMs\",\"ms\":" + ms + "}");
    if (reply.getInt("value") != ms || skiaHold() != ms) throw new AssertionError("Skia hold: " + reply);
  }

  private JSONObject resolution() throws Exception {
    return request("{\"command\":\"androidCanvasResolution\",\"action\":\"read\"}").getJSONObject("value");
  }

  private JSONObject changeLimit(String attachment, Number limit) throws Exception {
    return rawRequest(new JSONObject().put("command", "androidCanvasResolution").put("action", "set")
        .put("attachment", attachment).put("limit", limit).toString());
  }

  private void expectLimitError(String attachment, Number limit, String expected) throws Exception {
    JSONObject reply = changeLimit(attachment, limit);
    if (!expected.equals(reply.optString("code"))) throw new AssertionError("Limit " + limit + ": " + reply);
  }

  private void checkResolution(Bundle result, float density) throws Exception {
    JSONObject initial = resolution();
    String attachment = initial.getString("attachment");
    int width = initial.getInt("windowWidth"), height = initial.getInt("windowHeight");
    if (width != canvas.getWidth() || height != canvas.getHeight() || initial.getInt("limit") != 1080 ||
        Math.max(initial.getInt("renderWidth"), initial.getInt("renderHeight")) > 1920 ||
        Math.min(initial.getInt("renderWidth"), initial.getInt("renderHeight")) > 1080)
      throw new AssertionError("Unexpected initial canvas size: " + initial);
    expectLimitError("0", 720, "STALE_ATTACHMENT");
    for (Number value : new Number[]{-1, 239, 4321, 720.5}) expectLimitError(attachment, value, "INVALID_ARGUMENT");
    JSONObject before = state();
    JSONObject original = changeLimit(attachment, 0).getJSONObject("value");
    if (original.getInt("renderWidth") != width || original.getInt("renderHeight") != height)
      throw new AssertionError("Native resolution must use all host pixels: " + original);
    if (!changeLimit(attachment, 720).getBoolean("ok")) throw new AssertionError("720p rejected");
    JSONObject after = state();
    for (String field : new String[]{"surface", "camera", "documentId", "generation", "objects"})
      if (!before.get(field).toString().equals(after.get(field).toString()))
        throw new AssertionError("Resolution changed " + field);
    // 16:10 landscape and portrait, then a smaller-than-limit surface.
    for (int[] sample : new int[][]{{2560,1600,1152,720}, {1080,2400,576,1280}, {600,400,600,400}}) {
      resize(sample[0] / density, sample[1] / density, density);
      JSONObject size = resolution();
      if (size.getInt("limit") != 720 || size.getInt("renderWidth") != sample[2] ||
          size.getInt("renderHeight") != sample[3]) throw new AssertionError("Wrong fitted size: " + size);
    }
    resize(width / density, height / density, density);
    for (int limit : new int[]{240, 900, 1080, 1440, 2160, 4320, 813}) {
      JSONObject applied = changeLimit(attachment, limit).getJSONObject("value");
      if (applied.getInt("limit") != limit || resolution().getInt("limit") != limit)
        throw new AssertionError("Limit was not retained: " + applied);
    }
    result.putString("initialResolution", initial.toString());
    result.putString("customResolution", resolution().toString());
  }

  private JSONObject previewRequest(String action, String settings) throws Exception {
    CompletableFuture<String> result = new CompletableFuture<>();
    module.request(token, "{\"command\":\"androidInkPreview\",\"action\":\"" + action
        + "\",\"settings\":" + settings + "}", new JavaOnlyArray(),
        new PromiseImpl(values -> result.complete((String) values[0]),
                        error -> result.completeExceptionally(new AssertionError(error[0]))));
    return new JSONObject(result.get(5, TimeUnit.SECONDS));
  }

  private void checkPreviewDefaults(Bundle result) throws Exception {
    JSONObject value = previewRequest("read", "null").getJSONObject("value");
    JSONObject settings = value.getJSONObject("settings");
    if (!settings.getBoolean("roundSkiaPreview") || !settings.getBoolean("enabled") || !"round".equals(settings.getString("brushMode"))
        || !"region".equals(settings.getString("refreshStrategy"))
        || !"brush".equals(settings.getString("color")) || !"brush".equals(settings.getString("opacity"))
        || !"presented".equals(settings.getString("hideAfter"))
        || settings.getInt("showDelayMs") != 0 || settings.getInt("hideDelayMs") != 0)
      throw new AssertionError("Unexpected Android Demo ink defaults: " + value);
    // Read the SDK startup brush before the test overrides any pen settings.
    JSONObject brush = request("{\"command\":\"readInkBrush\"}").getJSONObject("value");
    if (brush.getInt("family") != 1 || brush.getDouble("size") != 4 || brush.getDouble("thinning") != 0)
      throw new AssertionError("Expected a fixed-width round pen at startup: " + brush);
    int eraserMode = state().getInt("eraserMode");
    if (eraserMode != 1) throw new AssertionError("Expected object eraser at startup");
    result.putString("inkDefaults", value.put("thinning", brush.getDouble("thinning"))
        .put("size", brush.getDouble("size")).put("eraserMode", eraserMode).toString());
    // Keep automated input on the canvas-local surface. Region mode owns the
    // physical display and is exercised separately on a dedicated S65.
    JSONObject local = previewRequest("configure", "{\"refreshStrategy\":\"surface\"}")
        .getJSONObject("value").getJSONObject("settings");
    if (!"surface".equals(local.getString("refreshStrategy")) || !local.getBoolean("roundSkiaPreview"))
      throw new AssertionError("Unable to switch to canvas-local preview");
    if (previewRequest("configure", "{\"roundSkiaPreview\":false}").getJSONObject("value")
        .getJSONObject("settings").getBoolean("roundSkiaPreview")) throw new AssertionError("Round preview toggle failed");
    if (previewRequest("configure", "{\"roundSkiaPreview\":0}").getBoolean("ok"))
      throw new AssertionError("Non-boolean round preview accepted");
    if (previewRequest("configure", "{\"enabled\":false}").getJSONObject("value")
        .getJSONObject("settings").getBoolean("enabled")) throw new AssertionError("Disable failed");
    if (!previewRequest("configure", "{\"enabled\":true}").getJSONObject("value")
        .getJSONObject("settings").getBoolean("enabled")) throw new AssertionError("Re-enable failed");
    if (previewRequest("read", "null").getJSONObject("value").getJSONObject("settings")
        .getBoolean("roundSkiaPreview")) throw new AssertionError("Acceleration reset round preview");
    previewRequest("configure", "{\"roundSkiaPreview\":true}");
    if (requireSurfacePreview) {
      for (int attempt = 0; attempt < 50; ++attempt) {
        value = previewRequest("read", "null").getJSONObject("value");
        if ("ready".equals(value.getString("status"))) return;
        SystemClock.sleep(100);
      }
      throw new AssertionError("S65 canvas preview did not become ready: " + value);
    }
  }

  private void checkPreviewFallback() throws Exception {
    JSONObject before = state();
    JSONObject reply = previewRequest("configure",
        "{\"enabled\":true,\"brushMode\":\"allInk\",\"color\":\"#123456\",\"opacity\":0.48,\"showDelayMs\":32,\"hideDelayMs\":80}");
    JSONObject value = reply.getJSONObject("value");
    JSONObject settings = value.getJSONObject("settings");
    if (!"unsupported".equals(value.getString("status")) || !settings.getBoolean("enabled")
        || !"surface".equals(settings.getString("refreshStrategy"))
        || !"allInk".equals(settings.getString("brushMode")) || !"#123456".equals(settings.getString("color"))
        || settings.getDouble("opacity") != 0.48 || settings.getInt("showDelayMs") != 32
        || settings.getInt("hideDelayMs") != 80 || !"presented".equals(settings.getString("hideAfter"))) {
      throw new AssertionError("Ordinary Android must accept preview settings and keep EGL: " + reply);
    }
    JSONObject maxDelay = previewRequest("configure", "{\"showDelayMs\":1000,\"hideDelayMs\":1000}")
        .getJSONObject("value").getJSONObject("settings");
    if (maxDelay.getInt("showDelayMs") != 1000 || maxDelay.getInt("hideDelayMs") != 1000)
      throw new AssertionError("One-second native timing was not applied");
    JSONObject region = previewRequest("configure", "{\"refreshStrategy\":\"region\"}").getJSONObject("value");
    if (!"unsupported".equals(region.getString("status"))
        || !"region".equals(region.getJSONObject("settings").getString("refreshStrategy"))
        || !region.getJSONObject("settings").getBoolean("enabled")) {
      throw new AssertionError("Ordinary Android must keep EGL when region refresh is selected");
    }
    JSONObject invalidStrategy = previewRequest("configure", "{\"enabled\":false,\"refreshStrategy\":\"auto\"}");
    if (!"INVALID_ARGUMENT".equals(invalidStrategy.optString("code"))
        || !"region".equals(previewRequest("read", "null").getJSONObject("value").getJSONObject("settings")
            .getString("refreshStrategy"))) throw new AssertionError("Invalid strategy was accepted");
    JSONObject badShow = previewRequest("configure", "{\"showDelayMs\":1001,\"hideDelayMs\":0}");
    if (!"INVALID_ARGUMENT".equals(badShow.optString("code"))) throw new AssertionError("Invalid show delay accepted");
    JSONObject rejected = previewRequest("configure", "{\"enabled\":false,\"hideDelayMs\":1001}");
    if (!"INVALID_ARGUMENT".equals(rejected.getString("code"))
        || !previewRequest("read", "null").getJSONObject("value").getJSONObject("settings").getBoolean("enabled")
        || !before.getString("generation").equals(state().getString("generation"))) {
      throw new AssertionError("Invalid preview settings must leave the session and document intact");
    }
    JSONObject round = previewRequest("configure", "{\"brushMode\":\"round\",\"refreshStrategy\":\"surface\"}")
        .getJSONObject("value").getJSONObject("settings");
    if (!"round".equals(round.getString("brushMode")) || !round.getBoolean("enabled")
        || !"surface".equals(round.getString("refreshStrategy")) || round.getInt("showDelayMs") != 1000
        || round.getInt("hideDelayMs") != 1000
        || !"#123456".equals(round.getString("color")) || round.getDouble("opacity") != 0.48) {
      throw new AssertionError("Switching brush modes must preserve the other settings");
    }
    previewRequest("configure", "{\"showDelayMs\":32,\"hideDelayMs\":80}");
    Class<?> overlay = AxiomCanvasView.class.getClassLoader().loadClass("dev.mostorm.axiom.xbh.XbhPreviewLayer");
    Method allowed = overlay.getDeclaredMethod("allowsBrush", long.class, boolean.class);
    allowed.setAccessible(true);
    if (!(Boolean) allowed.invoke(null, 1L, false) || (Boolean) allowed.invoke(null, 2L, false)
        || !(Boolean) allowed.invoke(null, 1L, true) || !(Boolean) allowed.invoke(null, 2L, true)
        || (Boolean) allowed.invoke(null, 0L, true) || (Boolean) allowed.invoke(null, 3L, true)) {
      throw new AssertionError("Experimental mode must widen eligibility only to persistent brushes");
    }
  }

  private long coveredPointer() throws Exception {
    Field session = AxiomCanvasView.class.getDeclaredField("inkSession");
    session.setAccessible(true);
    Object ink = session.get(canvas);
    Method covered = ink.getClass().getDeclaredMethod("coveredRoundPointer");
    covered.setAccessible(true);
    return (Long) covered.invoke(ink);
  }

  private long stylus(int action, long down, float x, float y) {
    Throwable[] failure = {null};
    long[] covered = {0};
    runOnMainSync(() -> {
      MotionEvent.PointerProperties property = new MotionEvent.PointerProperties();
      property.id = 0;
      property.toolType = MotionEvent.TOOL_TYPE_STYLUS;
      MotionEvent.PointerCoords point = new MotionEvent.PointerCoords();
      point.x = x;
      point.y = y;
      point.pressure = .5f;
      MotionEvent event = MotionEvent.obtain(down, SystemClock.uptimeMillis(), action, 1,
          new MotionEvent.PointerProperties[]{property}, new MotionEvent.PointerCoords[]{point},
          0, 0, 1, 1, 0, 0, InputDevice.SOURCE_STYLUS, 0);
      try {
        if (!canvas.dispatchTouchEvent(event)) throw new AssertionError("Stylus input rejected");
        covered[0] = coveredPointer();
      } catch (Throwable ex) { failure[0] = ex; }
      finally { event.recycle(); }
    });
    if (failure[0] != null) throw new AssertionError(failure[0]);
    return covered[0];
  }

  private void checkS65Coverage() throws Exception {
    int before = state().getInt("objects");
    for (int trial = 0; trial < 3; trial++) {
      boolean marker = trial == 2;
      request(marker ? "{\"command\":\"control\",\"kind\":\"preset\",\"profileId\":\"marker-compact-v1\",\"revision\":4}"
          : "{\"command\":\"control\",\"kind\":\"preset\",\"profileId\":\"round-handdrawn\",\"revision\":7}");
      request("{\"command\":\"control\",\"kind\":\"ink\",\"size\":12,\"color\":[0,0,1,1],\"opacity\":1}");
      previewRequest("configure", "{\"brushMode\":\"allInk\",\"roundSkiaPreview\":" + (trial == 1) + "}");
      long down = SystemClock.uptimeMillis();
      float y = 350 + trial * 90;
      if (stylus(MotionEvent.ACTION_DOWN, down, 180, y) != 0)
        throw new AssertionError("Cannot cover the preview before the first texture latch");
      boolean covered = false;
      for (int i = 1; i <= 28; ++i) {
        SystemClock.sleep(20);
        covered |= stylus(MotionEvent.ACTION_MOVE, down, 180 + 16*i, y) == 1;
      }
      if (stylus(MotionEvent.ACTION_UP, down, 640, y) != 0 || covered != (trial == 0))
        throw new AssertionError("Wrong S65 preview ownership for trial " + trial + " covered=" + covered);
      if (state().getInt("objects") != before + trial + 1) throw new AssertionError("Missing S65 stroke");
    }
    previewRequest("configure", "{\"brushMode\":\"round\",\"roundSkiaPreview\":true}");
  }

  private void checkInkFeedback() throws Exception {
    request("{\"command\":\"control\",\"kind\":\"preset\",\"profileId\":\"round-handdrawn\",\"revision\":7}");
    request("{\"command\":\"control\",\"kind\":\"ink\",\"size\":24,\"color\":[0.125,0.25,0.5,0.5],\"opacity\":0.5}");
    int before = state().getInt("objects");
    Field field = AxiomCanvasView.class.getDeclaredField("generation");
    field.setAccessible(true);
    Method input = AxiomCanvasView.class.getDeclaredMethod("inkInput", String.class, long.class, long.class,
        long[].class, float[].class, int.class, int.class, boolean.class, boolean.class, long[].class, float[].class);
    input.setAccessible(true);
    Method frame = AxiomCanvasView.class.getDeclaredMethod("inkFrame", String.class, long.class, long.class);
    frame.setAccessible(true);
    long[] commits = new long[2];
    Throwable[] failure = {null};
    runOnMainSync(() -> {
      try {
        long generation = field.getLong(canvas);
        long time = SystemClock.uptimeMillis() * 1_000_000L;
        long[] feedback = new long[3];
        float[] style = new float[5];
        if ((Boolean) input.invoke(canvas, token, generation + 1, 7L, new long[]{time},
            new float[]{70, 180, 1}, 0, 2, true, true, feedback, style)) {
          throw new AssertionError("A stale attachment accepted pen input");
        }
        for (int i = 0; i < commits.length; i++) {
          for (int phase = 0; phase < 3; phase++) {
            if (!(Boolean) input.invoke(canvas, token, generation, 7L, new long[]{++time},
                new float[]{70 + phase * 35, 180 + 40 * i, 1}, phase, 2, true, phase == 0, feedback, style)) {
              throw new AssertionError("Android ink feedback rejected stroke " + i + " phase " + phase);
            }
            if (phase == 0 && (feedback[0] != 1 || feedback[1] != 1 || style[0] != 24
                || style[1] != 0.125f || style[2] != 0.25f || style[3] != 0.5f || style[4] != 0.25f)) {
              throw new AssertionError("Round-pen feedback must carry the captured brush paint");
            }
          }
          commits[i] = feedback[2];
        }
        if (commits[0] == 0 || commits[1] <= commits[0]) {
          throw new AssertionError("Both strokes must commit without waiting for a render frame");
        }
        if ((Long) frame.invoke(canvas, token, generation + 1, 7L) != 0L) {
          throw new AssertionError("A stale attachment reported a frame");
        }
      } catch (Throwable error) {
        failure[0] = error;
      }
    });
    if (failure[0] != null) throw new AssertionError(failure[0]);
    boolean presented = false;
    for (int retry = 0; retry < 100 && !presented; retry++) {
      long[] observed = {0};
      runOnMainSync(() -> {
        try { observed[0] = (Long) frame.invoke(canvas, token, field.getLong(canvas), 0L); }
        catch (Throwable error) { failure[0] = error; }
      });
      if (failure[0] != null) throw new AssertionError(failure[0]);
      presented = observed[0] >= commits[1];
      if (!presented) SystemClock.sleep(30);
    }
    JSONObject after = state();
    if (!presented || after.getInt("objects") != before + 2 || after.getInt("activeContacts") != 0) {
      throw new AssertionError("Two pen strokes must reach the EGL canonical frame: " + after);
    }
    checkPreviewBrush(input, field, "fountain-pen-v1", 8, 2);
    checkPreviewBrush(input, field, "marker-compact-v1", 4, 2);
    checkPreviewBrush(input, field, "laser-transient", 2, 0);
    if (state().getInt("objects") != before + 2 || state().getInt("activeContacts") != 0) {
      throw new AssertionError("Cancelled brush previews must leave the document and contacts intact");
    }
  }

  private void checkPreviewBrush(Method input, Field generation, String profile, int revision, long kind)
      throws Exception {
    request("{\"command\":\"control\",\"kind\":\"preset\",\"profileId\":\"" + profile
        + "\",\"revision\":" + revision + "}");
    Throwable[] failure = {null};
    runOnMainSync(() -> {
      try {
        long time = SystemClock.uptimeMillis() * 1_000_000L;
        long[] feedback = new long[3];
        float[] style = new float[5];
        // The laser's ordinary lift finishes its transient trail without a
        // document operation. Other brushes are cancelled to test cleanup.
        for (int phase : new int[]{0, kind == 0 ? 2 : 3}) {
          if (!(Boolean) input.invoke(canvas, token, generation.getLong(canvas), 7L,
              new long[]{++time}, new float[]{72, 200, 1}, phase, 2, true, true, feedback, style)) {
            throw new AssertionError("Unexpected input rejection for " + profile + " phase " + phase);
          }
          if (phase == 0 && feedback[1] != kind) {
            throw new AssertionError(profile + " preview kind " + feedback[1] + ", expected " + kind);
          }
        }
      } catch (Throwable error) {
        failure[0] = error;
      }
    });
    if (failure[0] != null) throw new AssertionError(failure[0]);
  }

  private void resize(float width,float height,float density) throws Exception {
    Field generation=AxiomCanvasView.class.getDeclaredField("generation");
    generation.setAccessible(true);
    Method resize=AxiomCanvasView.class.getDeclaredMethod("resize",String.class,long.class,float.class,float.class,float.class);
    resize.setAccessible(true);
    Throwable[] failure={null};
    runOnMainSync(()->{
      try {
        // The live SurfaceViews keep the same windows across this resize.
        if(!(Boolean)resize.invoke(canvas,token,generation.getLong(canvas),width,height,density))
          throw new AssertionError("Android canvas rejected resize of its attached windows");
      }catch(Throwable ex){failure[0]=ex;}
    });
    if(failure[0]!=null)throw new AssertionError(failure[0]);
  }
  private void touch(int action,long down,long time,float x,float y) {
    Throwable[] failure={null};
    runOnMainSync(()->{
      MotionEvent event=MotionEvent.obtain(down,time,action,x,y,0);
      event.setSource(InputDevice.SOURCE_TOUCHSCREEN);
      try {if(!canvas.dispatchTouchEvent(event))throw new AssertionError("View rejected touch");}
      catch(Throwable ex){failure[0]=ex;}
      finally {event.recycle();}
    });
    if(failure[0]!=null)throw new AssertionError(failure[0]);
  }
  @Override public void onStart() {
    Bundle result=new Bundle();
    try {
      Intent intent=getTargetContext().getPackageManager().getLaunchIntentForPackage(getTargetContext().getPackageName());
      intent.addFlags(Intent.FLAG_ACTIVITY_NEW_TASK|Intent.FLAG_ACTIVITY_CLEAR_TASK);
      Activity activity=startActivitySync(intent);
      Throwable[] failure={null};float[] density={1};
      for(int retry=0;retry<100;++retry) {
        runOnMainSync(()->{
          canvas=(AxiomCanvasView)find(activity.getWindow().getDecorView());
          if(canvas!=null)try {
            Field g=AxiomCanvasView.class.getDeclaredField("generation");g.setAccessible(true);
            if(g.getLong(canvas)==0){canvas=null;return;}
            Field t=AxiomCanvasView.class.getDeclaredField("token");t.setAccessible(true);token=(String)t.get(canvas);
            ThemedReactContext context=(ThemedReactContext)canvas.getContext();
            module=context.getReactApplicationContext().getNativeModule(AxiomNativeModule.class);
            call=AxiomNativeModule.class.getDeclaredMethod("call",String.class,String.class,byte[].class);call.setAccessible(true);
            density[0]=canvas.getResources().getDisplayMetrics().density;
          }catch(Throwable ex){failure[0]=ex;}
        });
        if(failure[0]!=null)throw new AssertionError(failure[0]);
        if(canvas!=null)break;
        SystemClock.sleep(100);
      }
      if(canvas==null)throw new AssertionError("RN View did not attach");
      JSONObject initialCamera = state().getJSONObject("camera");
      request("{\"command\":\"control\",\"kind\":\"panConstraint\",\"horizontal\":false,\"vertical\":true}");
      request("{\"command\":\"control\",\"kind\":\"pan\",\"x\":12,\"y\":10}");
      JSONObject movedCamera = state().getJSONObject("camera");
      if (movedCamera.getDouble("x") != initialCamera.getDouble("x") ||
          movedCamera.getDouble("y") != initialCamera.getDouble("y") - 10)
        throw new AssertionError("Constrained JNI pan failed");
      request("{\"command\":\"control\",\"kind\":\"pan\",\"x\":0,\"y\":-10}");
      request("{\"command\":\"control\",\"kind\":\"panConstraint\",\"horizontal\":true,\"vertical\":true}");
      checkPreviewDefaults(result);
      if (skiaHold() != 0) throw new AssertionError("Expected immediate handoff by default");
      setSkiaHold(1000);
      checkResolution(result, density[0]);
      if (verifyInkPreview) checkPreviewFallback();
      if (skiaHold() != 1000) throw new AssertionError("Resize or native ink changed the Skia hold");
      result.putInt("skiaHoldMs", skiaHold());
      request("{\"command\":\"control\",\"kind\":\"tool\",\"value\":0}");
      request("{\"command\":\"control\",\"kind\":\"preset\",\"profileId\":\"round-handdrawn\",\"revision\":7}");
      int before=state().getInt("objects");float d=density[0];long down=SystemClock.uptimeMillis();
      // MotionEvent.obtain uses Android's zero-based single-finger ID 0.
      touch(MotionEvent.ACTION_DOWN,down,down,60*d,80*d);
      if(state().getInt("activeContacts")!=1)throw new AssertionError("Android pointer ID 0 did not enter Runtime");
      expectLimitError(resolution().getString("attachment"), 900, "BUSY");
      touch(MotionEvent.ACTION_MOVE,down,down+16,120*d,100*d);
      touch(MotionEvent.ACTION_MOVE,down,down+32,180*d,140*d);
      touch(MotionEvent.ACTION_UP,down,down+48,220*d,160*d);
      JSONObject after=state();
      if(after.getInt("activeContacts")!=0||after.getInt("objects")!=before+1)
        throw new AssertionError("Single-finger stroke did not commit: "+after);
      String committed=after.getString("generation");
      for(int retry=0;retry<100&&!committed.equals(after.getJSONObject("lastCommit").getString("presentedGeneration"));++retry) {
        SystemClock.sleep(30);
        after=state();
      }
      if(!committed.equals(after.getJSONObject("lastCommit").getString("presentedGeneration")))
        throw new AssertionError("Android committed the stroke without presenting it: "+after);
      setSkiaHold(0);
      if (!changeLimit(resolution().getString("attachment"), 1080).getBoolean("ok"))
        throw new AssertionError("Restore default limit before undo");
      request("{\"command\":\"control\",\"kind\":\"undo\"}");
      if(state().getInt("objects")!=before)throw new AssertionError("Undo lost stroke identity");
      request("{\"command\":\"control\",\"kind\":\"redo\"}");
      if(state().getInt("objects")!=before+1)throw new AssertionError("Redo lost stroke identity");
      long cancel=down+64;
      touch(MotionEvent.ACTION_DOWN,cancel,cancel,80*d,180*d);
      touch(MotionEvent.ACTION_CANCEL,cancel,cancel+16,100*d,200*d);
      JSONObject cancelled=state();
      if(cancelled.getInt("activeContacts")!=0||cancelled.getInt("objects")!=before+1)
        throw new AssertionError("Cancel mutated document or retained contact");
      JSONObject surface=cancelled.getJSONObject("surface");
      JSONObject camera=cancelled.getJSONObject("camera");
      float width=(float)surface.getDouble("width"),height=(float)surface.getDouble("height");
      for(float newHeight:new float[]{height*.7f,height}) {
        resize(width,newHeight,d);
        JSONObject resized=state(),resizedSurface=resized.getJSONObject("surface"),resizedCamera=resized.getJSONObject("camera");
        if(!resizedSurface.getBoolean("available")||Math.abs(resizedSurface.getDouble("height")-newHeight)>.01||
           resized.getInt("objects")!=before+1||resizedCamera.getDouble("scale")!=camera.getDouble("scale")||
           resizedCamera.getDouble("x")!=camera.getDouble("x")||resizedCamera.getDouble("y")!=camera.getDouble("y"))
          throw new AssertionError("Resize lost the surface, camera, or document: "+resized);
      }
      if (requireSurfacePreview) {
        checkS65Coverage();
        result.putString("inkPreview", "S65_ROUND_COVERAGE_PASSED");
      }
      if (verifyInkPreview) {
        checkInkFeedback();
        result.putString("inkPreview", "ORDINARY_ANDROID_FALLBACK_AND_EGL_HANDOFF_PASSED");
      }
      result.putString("state",state().toString());
      result.putString("status","SYNTHETIC_VIEW_JNI_RUNTIME_PASSED");finish(Activity.RESULT_OK,result);
    }catch(Throwable ex){
      result.putString("status","FAILED");result.putString("error",ex.toString());finish(Activity.RESULT_CANCELED,result);
    }
  }
}
