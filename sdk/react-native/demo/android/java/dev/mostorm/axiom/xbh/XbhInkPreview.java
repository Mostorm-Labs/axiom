package dev.mostorm.axiom.xbh;

import android.content.pm.ApplicationInfo;
import android.content.pm.PackageManager;
import android.os.Build;
import android.os.Handler;
import android.os.HandlerThread;
import android.util.Log;
import android.view.View;
import com.facebook.react.bridge.LifecycleEventListener;
import com.facebook.react.bridge.ReactApplicationContext;
import com.facebook.react.bridge.ReactContextBaseJavaModule;
import com.facebook.react.bridge.ReactMethod;
import com.facebook.react.bridge.RetryableMountingLayerException;
import com.facebook.react.bridge.UIManager;
import com.facebook.react.uimanager.IllegalViewOperationException;
import com.facebook.react.uimanager.UIManagerHelper;
import com.xbh.whiteboard.AccelerateDraw;
import dev.mostorm.axiom.AxiomCanvasView;
import java.util.Collections;
import java.util.Map;

final class XbhInkPreview extends ReactContextBaseJavaModule implements LifecycleEventListener {
    private static final String TAG = "AxiomXbhPreview";
    private static final String PRODUCT_METADATA = "dev.mostorm.axiom.xbh.product";
    private static final String SURFACE_DRIVER = "AML311D2 1.0.0_1.0.2";

    private final ReactApplicationContext context;
    private final AccelerateDraw driver;
    private HandlerThread thread;
    private XbhPreviewLayer layer;
    private volatile boolean destroyed;

    XbhInkPreview(ReactApplicationContext context) {
        super(context);
        this.context = context;
        driver = loadSurfaceDriver(context);
        if (driver != null) context.addLifecycleEventListener(this);
    }

    private static AccelerateDraw loadSurfaceDriver(ReactApplicationContext context) {
        if (!"S65".equals(Build.PRODUCT)) return null;
        try {
            ApplicationInfo info = context.getPackageManager().getApplicationInfo(
                    context.getPackageName(), PackageManager.GET_META_DATA);
            if (info.metaData == null || !Build.PRODUCT.equals(info.metaData.getString(PRODUCT_METADATA))) {
                return null;
            }
            System.loadLibrary("AccelerateDraw");
            AccelerateDraw driver = new AccelerateDraw();
            String version = driver.getVersion();
            if (SURFACE_DRIVER.equals(version)) {
                Log.i(TAG, "S65 canvas surface preview available via " + version);
                return driver;
            }
            Log.i(TAG, "Unqualified surface driver, keeping EGL preview");
        } catch (PackageManager.NameNotFoundException | RuntimeException | LinkageError error) {
            Log.w(TAG, "S65 surface preview unavailable, keeping EGL preview", error);
        }
        return null;
    }

    @Override public String getName() { return "AxiomXbhInkPreview"; }

    @Override public Map<String, Object> getConstants() {
        return Collections.singletonMap("available", driver != null);
    }

    @ReactMethod public void configure(int canvasTag, boolean enabled, double widthDp, double color) {
        if (driver == null || destroyed) return;
        context.runOnUiQueueThread(() -> {
            if (destroyed) return;
            if (!enabled || canvasTag <= 0) {
                releaseLayer();
                return;
            }
            AxiomCanvasView canvas = resolveCanvas(canvasTag);
            if (layer != null && layer.host() != canvas) releaseLayer();
            if (canvas == null) return;
            if (layer == null) {
                if (thread == null) {
                    thread = new HandlerThread("axiom-s65-surface");
                    thread.start();
                }
                layer = new XbhPreviewLayer(canvas, new Handler(thread.getLooper()), driver);
            }
            float width = Double.isFinite(widthDp) && widthDp > 0 ? (float) Math.min(widthDp, 256.0) : 0f;
            boolean validColor = Double.isFinite(color) && color >= Integer.MIN_VALUE && color <= Integer.MAX_VALUE;
            layer.setInk(width, validColor ? (int) color : 0);
        });
    }

    private AxiomCanvasView resolveCanvas(int canvasTag) {
        try {
            UIManager manager = UIManagerHelper.getUIManagerForReactTag(context, canvasTag);
            View view = manager == null ? null : manager.resolveView(canvasTag);
            return view instanceof AxiomCanvasView ? (AxiomCanvasView) view : null;
        } catch (IllegalViewOperationException | RetryableMountingLayerException staleView) {
            return null;
        }
    }

    private void releaseLayer() {
        if (layer == null) return;
        layer.close();
        layer = null;
    }

    @Override public void onHostResume() {}

    @Override public void onHostPause() {
        if (layer != null) layer.cancel();
    }

    @Override public void onHostDestroy() { releaseLayer(); }

    @Override public void invalidate() {
        destroyed = true;
        if (driver != null) {
            context.removeLifecycleEventListener(this);
            context.runOnUiQueueThread(() -> {
                releaseLayer();
                if (thread != null) thread.quitSafely();
                thread = null;
            });
        }
        super.invalidate();
    }
}
