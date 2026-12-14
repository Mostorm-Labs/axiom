package dev.mostorm.axiom.xbh;

import android.graphics.Bitmap;
import android.graphics.Canvas;
import android.graphics.Color;
import android.graphics.Paint;
import android.graphics.SurfaceTexture;
import android.os.Build;
import android.os.Handler;
import android.os.HandlerThread;
import android.os.Looper;
import android.os.Process;
import android.os.SystemClock;
import android.util.Log;
import android.view.InputDevice;
import android.view.MotionEvent;
import android.view.Surface;
import android.view.TextureView;
import android.widget.FrameLayout;

import com.xbh.whiteboard.AccelerateDraw;

import java.util.Arrays;

/** Owns brush admission for both S65 preview strategies. All firmware calls share one worker. */
final class XbhPreviewLayer {
    private static final String TAG = "AxiomXbhPreview";
    private static final String DRIVER_VERSION = "AML311D2 1.0.0_1.0.2";
    // The S65 driver expects a fixed, aligned packed RGBA window.
    private static final int WIDTH = 1024;
    private static final int HEIGHT = 512;
    private static final int SLOT_COUNT = 3;
    private static final int MAX_POINTS = 64;
    private static final int FRAME_INTERVAL_MS = 16;
    private static final float PEN_MAJOR_LIMIT = 3;
    // Values from axiom_android_ink_kind in the native host ABI.
    private static final long ROUND_INK = 1;
    private static final long OTHER_INK = 2;

    private static Handler surfaceWorker;
    // Only the dedicated worker may access the firmware driver.
    private static AccelerateDraw driver;
    private static boolean driverChecked;

    private final FrameLayout host;
    private final Handler ui = new Handler(Looper.getMainLooper());
    private final Slot[] slots = new Slot[SLOT_COUNT];
    private final Handler worker;
    private final XbhRegionPreview region;
    private boolean driverReady;
    private boolean closed;
    private volatile boolean failed;
    private boolean allInk;
    private int colorOverride;
    private float opacityOverride;
    private int showDelayMs;
    private boolean hideOnLift;
    private int hideDelayMs;
    private int pointer = -1;
    private float downX, downY;
    private long downAt;
    private Slot active;
    private boolean roundContact;

    static boolean isSupportedDevice() {
        return "S65".equals(Build.PRODUCT) && Process.is64Bit()
                && Arrays.asList(Build.SUPPORTED_64_BIT_ABIS).contains("arm64-v8a");
    }

    private static Handler worker() {
        if (surfaceWorker == null) {
            HandlerThread thread = new HandlerThread("axiom-s65-preview");
            thread.start();
            surfaceWorker = new Handler(thread.getLooper());
        }
        return surfaceWorker;
    }

    XbhPreviewLayer(FrameLayout host, boolean direct) {
        this.host = host;
        if (!isSupportedDevice()) throw new IllegalArgumentException("Unsupported S65 preview host");
        worker = worker();
        region = direct ? new XbhRegionPreview(host, worker) : null;
        worker.post(() -> {
            if (!driverChecked) {
                driverChecked = true;
                try {
                    System.loadLibrary("AccelerateDraw");
                    AccelerateDraw candidate = new AccelerateDraw();
                    if (DRIVER_VERSION.equals(candidate.getVersion())) driver = candidate;
                } catch (RuntimeException | LinkageError error) {
                    Log.w(TAG, "S65 firmware preview unavailable", error);
                }
            }
            boolean available = driver != null && (region == null || region.prepare(driver));
            ui.post(() -> {
                if (closed) return;
                if (!available) {
                    failed = true;
                    return;
                }
                driverReady = true;
                if (region != null) return;
                for (int i = 0; i < slots.length; ++i) {
                    Slot slot = new Slot();
                    slots[i] = slot;
                    host.addView(slot, new FrameLayout.LayoutParams(WIDTH, HEIGHT));
                }
                resize();
            });
        });
    }

    boolean hasFailed() { return failed || (region != null && region.failed()); }

    boolean isReady() {
        if (closed || hasFailed() || !driverReady) return false;
        if (region != null) return true;
        for (Slot slot : slots) if (slot != null && slot.target != null) return true;
        return false;
    }

    void configure(boolean all, int rgb, float opacity, int delay, boolean onLift, int hold) {
        allInk = all;
        colorOverride = rgb;
        opacityOverride = opacity;
        showDelayMs = delay;
        hideOnLift = onLift;
        hideDelayMs = hold;
    }

    void resize() {
        cancel();
        for (Slot slot : slots) {
            if (slot == null) continue;
            slot.measure(TextureView.MeasureSpec.makeMeasureSpec(WIDTH, TextureView.MeasureSpec.EXACTLY),
                    TextureView.MeasureSpec.makeMeasureSpec(HEIGHT, TextureView.MeasureSpec.EXACTLY));
            slot.layout(0, 0, WIDTH, HEIGHT);
            slot.setScaleX(host.getWidth() / (float) WIDTH);
            slot.setScaleY(host.getHeight() / (float) HEIGHT);
        }
    }

    boolean tracks(MotionEvent event, int phase) {
        if (event.getPointerCount() != 1) {
            cancel();
            return false;
        }
        if (phase == 0) {
            cancelActive();
            if (isReady() && host.hasWindowFocus() && (region != null || freeSlot() != null) && isPen(event)) {
                pointer = event.getPointerId(0);
                downX = event.getX();
                downY = event.getY();
                downAt = event.getEventTime();
            }
        }
        // Never hold the display while Runtime commits a stroke or waits for EGL.
        if (region != null && (phase == 2 || phase == 3)) region.cancel();
        return pointer == event.getPointerId(0);
    }

    boolean needsStyle() { return region != null ? !region.hasContact() : active == null; }

    private static boolean isPen(MotionEvent event) {
        int tool = event.getToolType(0);
        if (tool == MotionEvent.TOOL_TYPE_ERASER) return false;
        if (tool == MotionEvent.TOOL_TYPE_STYLUS || event.isFromSource(InputDevice.SOURCE_STYLUS)) return true;
        // Some S65 pens are reported as narrow physical touch contacts.
        return tool == MotionEvent.TOOL_TYPE_FINGER && event.getTouchMajor(0) > 0
                && event.getTouchMajor(0) < PEN_MAJOR_LIMIT && event.getToolMajor(0) < PEN_MAJOR_LIMIT;
    }

    private Slot freeSlot() {
        for (Slot slot : slots) if (slot != null && slot.target != null && slot.stroke == null) return slot;
        return null;
    }

    private static boolean allowsBrush(long kind, boolean allInk) {
        return kind == ROUND_INK || (kind == OTHER_INK && allInk);
    }

    void observe(MotionEvent event, int phase, boolean accepted, long[] feedback, float[] style, float density) {
        if (!accepted || phase == 3 || hasFailed()) {
            cancelActive();
            return;
        }
        if (phase == 2) {
            if (active != null) {
                active.release(feedback[2], event);
                active = null;
            }
            pointer = -1;
            return;
        }
        if (feedback[0] == 0) {
            if (!needsStyle()) cancelActive();
            return;
        }
        if (needsStyle()) {
            long kind = feedback[1];
            roundContact = kind == ROUND_INK;
            if (!allowsBrush(kind, allInk)) {
                pointer = -1;
                return;
            }
            float opacity = opacityOverride < 0 ? style[4] : opacityOverride;
            float width = Math.min(style[0] * density, 1024);
            if (!(width > 0) || !(opacity > 0) || host.getWidth() <= 0 || host.getHeight() <= 0) {
                pointer = -1;
                return;
            }
            int rgb = colorOverride < 0
                    ? Color.rgb(Math.round(style[1] * 255), Math.round(style[2] * 255), Math.round(style[3] * 255))
                    : 0xff000000 | colorOverride;
            if (region != null) {
                if (!region.begin(event, downX, downY, width, rgb, opacity, downAt + showDelayMs)) pointer = -1;
                return;
            }
            Slot slot = freeSlot();
            if (slot == null) { pointer = -1; return; }
            active = slot;
            slot.stroke = new Stroke(slot.target, width, rgb, opacity,
                    WIDTH / (float) host.getWidth(), HEIGHT / (float) host.getHeight(),
                    downAt + showDelayMs, hideOnLift, hideDelayMs);
            slot.append(event, true);
        } else if (region != null) {
            region.append(event);
        } else {
            active.append(event, false);
        }
    }

    // Keep the fallback until this contact has a real texture latch or firmware update.
    // A ready driver alone does not mean that the stroke has become visible.
    long coveredRoundPointer() {
        if (pointer < 0 || !roundContact || !isReady() || !host.hasWindowFocus()) return 0;
        boolean shown = region != null ? region.hasDrawing() : active != null && active.shown;
        return shown ? pointer + 1L : 0;
    }

    boolean hasReleasedStrokes() {
        for (Slot slot : slots) if (slot != null && slot.handoff != null) return true;
        return false;
    }

    void onFrame(long presented) {
        long now = SystemClock.uptimeMillis();
        // The texture update is dispatched to RenderThread. A subsequent
        // frame also observes the latch if the update callback ran first.
        if (active != null) active.show();
        for (Slot slot : slots) {
            if (slot != null && slot.handoff != null && slot.handoff.shouldRetire(presented, now)) slot.clear();
        }
    }

    private void cancelActive() {
        pointer = -1;
        roundContact = false;
        if (region != null) region.cancel();
        if (active != null) active.clear();
        active = null;
    }

    void cancel() {
        cancelActive();
        for (Slot slot : slots) if (slot != null) slot.clear();
    }

    void close() {
        closed = true;
        cancel();
        if (region != null) region.close();
        // SurfaceView.surfaceDestroyed may run inside ViewGroup's visibility
        // traversal. Removing sibling TextureViews there invalidates its child list.
        ui.post(() -> {
            for (Slot slot : slots) {
                if (slot == null) continue;
                if (slot.getParent() == host) host.removeView(slot);
                worker.post(slot::releaseBitmap);
            }
        });
    }

    private static final class Stroke {
        final Surface target;
        final float width, opacity, scaleX, scaleY;
        final int color;
        final long showAt;
        final boolean onLift;
        final int hold;
        // refreshSurface posts an ANativeWindow buffer with an automatic
        // monotonic timestamp. A previous stroke's latch cannot unlock this one.
        volatile long firstSubmissionNs = Long.MAX_VALUE;

        Stroke(Surface target, float width, int color, float opacity, float scaleX, float scaleY,
               long showAt, boolean onLift, int hold) {
            this.target = target;
            this.width = width;
            this.color = color;
            this.opacity = opacity;
            this.scaleX = scaleX;
            this.scaleY = scaleY;
            this.showAt = showAt;
            this.onLift = onLift;
            this.hold = hold;
        }
    }

    private final class Slot extends TextureView implements TextureView.SurfaceTextureListener {
        private final Paint opacityPaint = new Paint();
        private Surface target;
        private volatile Stroke stroke;
        private InkPreviewHandoff handoff;
        private boolean shown;

        // The worker never holds this lock while it draws or calls the firmware.
        private final Object pointLock = new Object();
        private final float[] pending = new float[MAX_POINTS * 2];
        private int pendingCount;
        private long nextFrame;
        private final Runnable drawFrame = this::draw;

        private final float[] drawing = new float[MAX_POINTS * 2];
        private Bitmap bitmap;
        private Canvas painting;
        private final Paint brush = new Paint(Paint.ANTI_ALIAS_FLAG);
        private Stroke drawn;
        private float lastX, lastY;

        Slot() {
            super(host.getContext());
            setOpaque(false);
            setPivotX(0);
            setPivotY(0);
            setImportantForAccessibility(IMPORTANT_FOR_ACCESSIBILITY_NO);
            setSurfaceTextureListener(this);
            setLayerPaint(opacityPaint);
            setOpacity(0);
        }

        private void setOpacity(float value) {
            // Keep updating the texture even at zero opacity, so a recycled
            // surface cannot show its previous stroke when the new pen lands.
            int alpha = Math.round(value * 255);
            if (opacityPaint.getAlpha() == alpha) return;
            opacityPaint.setAlpha(alpha);
            // TextureView.setLayerPaint invalidates only when its Paint changes identity.
            invalidate();
        }

        private void append(MotionEvent event, boolean first) {
            synchronized (pointLock) {
                boolean waiting = pendingCount > 0;
                if (first) appendPoint(downX, downY);
                int history = event.getHistorySize();
                for (int i = Math.max(0, history - MAX_POINTS + 1); i < history; ++i) {
                    appendPoint(event.getHistoricalX(0, i), event.getHistoricalY(0, i));
                }
                appendPoint(event.getX(), event.getY());
                if (!waiting && pendingCount > 0) {
                    long when = Math.max(SystemClock.uptimeMillis(), nextFrame);
                    nextFrame = when + FRAME_INTERVAL_MS;
                    worker.postAtTime(drawFrame, when);
                }
            }
        }

        private void appendPoint(float x, float y) {
            if (!Float.isFinite(x) || !Float.isFinite(y)) return;
            int index = Math.min(pendingCount, MAX_POINTS - 1) * 2;
            pending[index] = x;
            pending[index + 1] = y;
            pendingCount = index / 2 + 1;
        }

        private void draw() {
            final Stroke batch;
            final int count;
            synchronized (pointLock) {
                batch = stroke;
                count = pendingCount;
                System.arraycopy(pending, 0, drawing, 0, count * 2);
                pendingCount = 0;
            }
            if (batch == null || count == 0 || failed || !batch.target.isValid() || XbhRegionPreview.inUse()) return;
            try {
                if (bitmap == null) {
                    bitmap = Bitmap.createBitmap(WIDTH, HEIGHT, Bitmap.Config.ARGB_8888);
                    painting = new Canvas(bitmap);
                    brush.setStrokeCap(Paint.Cap.ROUND);
                }
                boolean first = batch != drawn;
                if (first) bitmap.eraseColor(0);
                brush.setColor(batch.color);
                brush.setStrokeWidth(batch.width);
                painting.save();
                painting.scale(batch.scaleX, batch.scaleY);
                for (int i = 0; i < count * 2; i += 2) {
                    float x = drawing[i], y = drawing[i + 1];
                    if (first && i == 0) painting.drawCircle(x, y, batch.width / 2, brush);
                    else painting.drawLine(lastX, lastY, x, y, brush);
                    lastX = x;
                    lastY = y;
                }
                painting.restore();
                drawn = batch;
                if (stroke != batch) return;
                // The framebuffer acceleration mode pauses the entire display.
                // Only submit pixels to this canvas-owned Surface.
                if (first) batch.firstSubmissionNs = System.nanoTime();
                driver.refreshSurface(batch.target, bitmap);
            } catch (RuntimeException | LinkageError | OutOfMemoryError error) {
                failed = true;
                ui.post(XbhPreviewLayer.this::cancel);
                Log.w(TAG, "S65 preview disabled, keeping the EGL layers", error);
            }
        }

        private void show() {
            Stroke current = stroke;
            if (current == null || handoff != null || shown || failed || !host.hasWindowFocus()
                    || SystemClock.uptimeMillis() < current.showAt) return;
            SurfaceTexture texture = getSurfaceTexture();
            if (texture == null || texture.getTimestamp() < current.firstSubmissionNs) return;
            shown = true;
            setOpacity(current.opacity);
        }

        void release(long generation, MotionEvent event) {
            if (!shown || generation == 0) {
                clear();
                return;
            }
            if (!stroke.onLift) append(event, false);
            handoff = new InkPreviewHandoff();
            handoff.release(generation, SystemClock.uptimeMillis(), stroke.onLift, stroke.hold);
            if (stroke.onLift && stroke.hold == 0) clear();
        }

        void clear() {
            setOpacity(0);
            shown = false;
            handoff = null;
            synchronized (pointLock) {
                stroke = null;
                worker.removeCallbacks(drawFrame);
                pendingCount = 0;
                nextFrame = 0;
            }
        }

        void releaseBitmap() {
            if (bitmap != null) bitmap.recycle();
            bitmap = null;
            painting = null;
        }

        @Override public void onSurfaceTextureAvailable(SurfaceTexture texture, int width, int height) {
            if (width == WIDTH && height == HEIGHT) target = new Surface(texture);
        }

        @Override public void onSurfaceTextureSizeChanged(SurfaceTexture texture, int width, int height) {
            loseTarget();
            onSurfaceTextureAvailable(texture, width, height);
        }

        private void loseTarget() {
            if (active == this) cancelActive();
            else clear();
            Surface old = target;
            target = null;
            if (old != null) worker.post(old::release);
        }

        @Override public boolean onSurfaceTextureDestroyed(SurfaceTexture texture) {
            loseTarget();
            // Abandon the consumer immediately. This unblocks a producer
            // waiting for a buffer while its view is no longer being drawn.
            // Release the separate producer Surface after its in-flight copy.
            return true;
        }

        @Override public void onSurfaceTextureUpdated(SurfaceTexture texture) { show(); }
    }
}
