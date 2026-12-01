package dev.mostorm.axiom.xbh;

import android.graphics.Bitmap;
import android.graphics.Canvas;
import android.graphics.Paint;
import android.graphics.SurfaceTexture;
import android.os.Handler;
import android.os.Looper;
import android.os.SystemClock;
import android.util.Log;
import android.view.InputDevice;
import android.view.MotionEvent;
import android.view.Surface;
import android.view.TextureView;
import android.view.View;
import android.widget.FrameLayout;
import com.xbh.whiteboard.AccelerateDraw;
import dev.mostorm.axiom.AxiomCanvasView;

/** Mirrors a live round stroke into a canvas-owned texture using the S65 window API. */
final class XbhPreviewLayer extends TextureView implements TextureView.SurfaceTextureListener {
    private static final String TAG = "AxiomXbhPreview";
    // A fixed, aligned size matches the qualified driver's packed RGBA copy.
    private static final int WIDTH = 1024;
    private static final int HEIGHT = 512;
    private static final long FRAME_INTERVAL_MS = 16;
    private static final int MAX_PENDING_POINTS = 64;
    private static final float PEN_MAJOR_LIMIT = 3f;

    private final AxiomCanvasView host;
    private final Handler worker;
    private final AccelerateDraw driver;
    private final Handler ui = new Handler(Looper.getMainLooper());
    private final Runnable drawFrame = this::drawPending;
    private final View.OnLayoutChangeListener onLayout = (view, l, t, r, b, oldL, oldT, oldR, oldB) -> {
        if (r - l != oldR - oldL || b - t != oldB - oldT) place();
    };

    private Surface target;
    private float widthDp;
    private int color;
    private int pointer = -1;
    private Stroke activeStroke;
    private volatile long stroke;
    private volatile boolean failed;

    // Keep input batches in order without blocking the UI on the vendor's window copy.
    private final Object pointLock = new Object();
    private final float[] pending = new float[MAX_PENDING_POINTS * 2];
    private int pendingCount;
    private Stroke pendingStroke;
    private long nextFrameTime;

    // Accessed only by the worker.
    private final float[] drawing = new float[MAX_PENDING_POINTS * 2];
    private Bitmap bitmap;
    private Canvas painting;
    private final Paint paint = new Paint(Paint.ANTI_ALIAS_FLAG);
    private long drawnStroke = -1;
    private float lastX;
    private float lastY;

    private static final class Stroke {
        final Surface target;
        final long id;
        final float width;
        final int color;
        final float scaleX;
        final float scaleY;

        Stroke(Surface target, long id, float width, int color, float scaleX, float scaleY) {
            this.target = target;
            this.id = id;
            this.width = width;
            this.color = color;
            this.scaleX = scaleX;
            this.scaleY = scaleY;
        }
    }

    XbhPreviewLayer(AxiomCanvasView host, Handler worker, AccelerateDraw driver) {
        super(host.getContext());
        this.host = host;
        this.worker = worker;
        this.driver = driver;
        setOpaque(false);
        setPivotX(0);
        setPivotY(0);
        setFocusable(false);
        setImportantForAccessibility(IMPORTANT_FOR_ACCESSIBILITY_NO);
        setSurfaceTextureListener(this);
        host.addView(this, new FrameLayout.LayoutParams(WIDTH, HEIGHT));
        host.addOnLayoutChangeListener(onLayout);
        host.setOnTouchListener(this::observe);
        place();
    }

    AxiomCanvasView host() { return host; }

    private void place() {
        cancel();
        // The React-managed parent may already be laid out when this native child is added.
        measure(MeasureSpec.makeMeasureSpec(WIDTH, MeasureSpec.EXACTLY),
                MeasureSpec.makeMeasureSpec(HEIGHT, MeasureSpec.EXACTLY));
        layout(0, 0, WIDTH, HEIGHT);
        setScaleX(host.getWidth() / (float) WIDTH);
        setScaleY(host.getHeight() / (float) HEIGHT);
    }

    void setInk(float width, int argb) {
        if (widthDp == width && color == argb) return;
        cancel();
        widthDp = width;
        color = argb;
    }

    private boolean observe(View view, MotionEvent event) {
        if (failed || target == null || !hasWindowFocus() || widthDp <= 0 || (color >>> 24) == 0
                || host.getWidth() == 0 || host.getHeight() == 0 || event.getPointerCount() != 1) {
            if (pointer != -1) cancel();
            return false;
        }
        switch (event.getActionMasked()) {
            case MotionEvent.ACTION_DOWN:
                cancel();
                if (isPen(event)) {
                    pointer = event.getPointerId(0);
                    float width = widthDp * host.getResources().getDisplayMetrics().density;
                    activeStroke = new Stroke(target, stroke, width, color,
                            WIDTH / (float) host.getWidth(), HEIGHT / (float) host.getHeight());
                    submit(event);
                }
                break;
            case MotionEvent.ACTION_MOVE:
                if (pointer == event.getPointerId(0)) submit(event);
                break;
            default:
                if (pointer != -1) cancel();
                break;
        }
        return false; // AxiomCanvasView still owns the original gesture.
    }

    private static boolean isPen(MotionEvent event) {
        if (event.getToolType(0) == MotionEvent.TOOL_TYPE_STYLUS || event.isFromSource(InputDevice.SOURCE_STYLUS)) {
            return true;
        }
        // The S65 can report a narrow physical pen contact as FINGER. Remote taps have major == 0.
        return event.getToolType(0) == MotionEvent.TOOL_TYPE_FINGER
                && event.getTouchMajor(0) > 0 && event.getTouchMajor(0) < PEN_MAJOR_LIMIT
                && event.getToolMajor(0) < PEN_MAJOR_LIMIT;
    }

    private void submit(MotionEvent event) {
        synchronized (pointLock) {
            boolean waitingForFrame = pendingCount > 0;
            int historySize = event.getHistorySize();
            for (int i = Math.max(0, historySize - MAX_PENDING_POINTS + 1); i < historySize; ++i) {
                appendPoint(event.getHistoricalX(0, i), event.getHistoricalY(0, i));
            }
            appendPoint(event.getX(), event.getY());
            if (waitingForFrame || pendingCount == 0) return;
            pendingStroke = activeStroke;
            long frameTime = Math.max(SystemClock.uptimeMillis(), nextFrameTime);
            nextFrameTime = frameTime + FRAME_INTERVAL_MS;
            if (!worker.postAtTime(drawFrame, frameTime)) {
                pendingStroke = null;
                pendingCount = 0;
            }
        }
    }

    private void appendPoint(float x, float y) {
        if (!Float.isFinite(x) || !Float.isFinite(y)) return;
        // Under load keep the most recent tip when the batch fills.
        int at = Math.min(pendingCount, MAX_PENDING_POINTS - 1) * 2;
        pending[at] = x;
        pending[at + 1] = y;
        pendingCount = at / 2 + 1;
    }

    private void drawPending() {
        final Stroke batch;
        final int count;
        synchronized (pointLock) {
            batch = pendingStroke;
            count = pendingCount;
            System.arraycopy(pending, 0, drawing, 0, count * 2);
            pendingStroke = null;
            pendingCount = 0;
        }
        if (batch == null || failed || batch.id != stroke || !batch.target.isValid()) return;
        try {
            if (bitmap == null) {
                bitmap = Bitmap.createBitmap(WIDTH, HEIGHT, Bitmap.Config.ARGB_8888);
                painting = new Canvas(bitmap);
                paint.setStrokeCap(Paint.Cap.ROUND);
            }
            boolean first = drawnStroke != batch.id;
            if (first) bitmap.eraseColor(0);
            // The layer supplies opacity once, including where round segments overlap.
            paint.setColor(batch.color | 0xff000000);
            paint.setStrokeWidth(batch.width);
            painting.save();
            painting.scale(batch.scaleX, batch.scaleY);
            for (int i = 0; i < count * 2; i += 2) {
                float x = drawing[i];
                float y = drawing[i + 1];
                if (first && i == 0) {
                    painting.drawCircle(x, y, batch.width / 2, paint);
                } else {
                    painting.drawLine(lastX, lastY, x, y, paint);
                }
                lastX = x;
                lastY = y;
            }
            painting.restore();
            drawnStroke = batch.id;
            if (batch.id != stroke) return;
            // The OEM's framebuffer APIs stop display-wide composition. Use only this window copy.
            driver.refreshSurface(batch.target, bitmap);
            if (first) {
                ui.post(() -> {
                    if (batch.id == stroke && hasWindowFocus()) setAlpha((batch.color >>> 24) / 255f);
                });
                Log.d(TAG, "Posted canvas-local S65 pen preview");
            }
        } catch (RuntimeException | LinkageError | OutOfMemoryError error) {
            failed = true;
            ui.post(this::cancel);
            Log.w(TAG, "S65 surface preview disabled, keeping EGL preview", error);
        }
    }

    void cancel() {
        ++stroke;
        pointer = -1;
        activeStroke = null;
        synchronized (pointLock) {
            worker.removeCallbacks(drawFrame);
            pendingStroke = null;
            pendingCount = 0;
            nextFrameTime = 0;
        }
        if (target != null) setAlpha(0);
    }

    void close() {
        cancel();
        host.setOnTouchListener(null);
        host.removeOnLayoutChangeListener(onLayout);
        host.removeView(this);
        worker.post(() -> {
            if (bitmap != null) bitmap.recycle();
            bitmap = null;
            painting = null;
        });
    }

    @Override public void onWindowFocusChanged(boolean focused) {
        super.onWindowFocusChanged(focused);
        if (!focused) cancel();
        else if (target == null) setAlpha(1);
    }

    @Override public void onSurfaceTextureAvailable(SurfaceTexture texture, int width, int height) {
        if (width == WIDTH && height == HEIGHT) {
            target = new Surface(texture);
            Log.d(TAG, "S65 canvas texture ready");
        }
    }

    @Override public void onSurfaceTextureSizeChanged(SurfaceTexture texture, int width, int height) {
        cancel();
        Surface previous = target;
        target = null;
        if (previous != null) worker.post(previous::release);
        onSurfaceTextureAvailable(texture, width, height);
    }

    @Override public boolean onSurfaceTextureDestroyed(SurfaceTexture texture) {
        cancel();
        Surface previous = target;
        target = null;
        worker.post(() -> {
            if (previous != null) previous.release();
            texture.release();
        });
        return false; // Release after any already-running OEM window copy.
    }

    @Override public void onSurfaceTextureUpdated(SurfaceTexture texture) {}
}
