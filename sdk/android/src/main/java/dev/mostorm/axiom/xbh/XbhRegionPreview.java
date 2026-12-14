package dev.mostorm.axiom.xbh;

import android.graphics.Bitmap;
import android.graphics.Canvas;
import android.graphics.Paint;
import android.graphics.Point;
import android.graphics.Rect;
import android.os.Handler;
import android.os.SystemClock;
import android.util.Log;
import android.view.Display;
import android.view.MotionEvent;
import android.view.Surface;
import android.view.View;

import com.xbh.whiteboard.AccelerateDraw;

/** Experimental S65 display takeover. Only the shared firmware worker touches the driver or bitmap. */
final class XbhRegionPreview {
    private static final String TAG = "AxiomXbhPreview";
    private static final int MAX_POINTS = 64;
    private static final long IDLE_MS = 800;
    private static final long MAX_HOLD_MS = 8000;
    private static Contact owner; // One physical display, even with multiple attached RN boards.
    private static InkRegionDriver<Bitmap> displayDriver;
    // Unlock runs asynchronously inside the firmware. Do not tear down the framebuffer at pen-up.
    private static final Runnable dispose = () -> {
        try {
            if (displayDriver != null && owner == null) displayDriver.disposeIfIdle();
        } catch (RuntimeException | LinkageError | OutOfMemoryError error) {
            Log.e(TAG, "Failed to dispose idle S65 driver", error);
        }
    };

    private final View host;
    private final Handler worker;
    private final Point screen = new Point();
    private volatile Contact current;
    private volatile boolean failed;
    private AccelerateDraw driver;
    private Bitmap pixels;
    private Canvas canvas;
    private final Paint brush = new Paint(Paint.ANTI_ALIAS_FLAG);

    XbhRegionPreview(View host, Handler worker) {
        this.host = host;
        this.worker = worker;
        Display display = host.getDisplay();
        if (display != null && display.getDisplayId() == Display.DEFAULT_DISPLAY) display.getRealSize(screen);
    }

    static boolean inUse() { return owner != null; }
    boolean failed() { return failed; }
    boolean hasContact() { return current != null; }
    boolean hasDrawing() {
        Contact contact = current;
        return contact != null && !contact.finished && contact.regions > 0;
    }

    private static InkRegionDriver<Bitmap> displayAdapter(AccelerateDraw device) {
        return new InkRegionDriver<Bitmap>() {
            @Override void init(int w, int h) { device.accelerateInit(w, h); }
            @Override void start() { device.startAccelerateDraw(); }
            @Override void finishDrawing(Bitmap frame) { device.refreshSurface(null, frame); }
            @Override boolean stop() { return device.stopAccelerateDraw(); }
            @Override void deinit() { device.accelerateDeInit(); }
        };
    }

    boolean prepare(AccelerateDraw device) {
        // The legacy API indexes a display-sized bitmap even for a small dirty rectangle.
        if (screen.x != 3840 || screen.y != 2160) return false;
        try {
            if (displayDriver == null) displayDriver = displayAdapter(device);
            if (displayDriver.failed()) return false;
            driver = device;
            pixels = Bitmap.createBitmap(screen.x, screen.y, Bitmap.Config.ARGB_8888);
            canvas = new Canvas(pixels);
            brush.setStrokeCap(Paint.Cap.ROUND);
            return true;
        } catch (RuntimeException | OutOfMemoryError error) {
            fail(error);
            return false;
        }
    }

    boolean begin(MotionEvent event, float x, float y, float width, int rgb, float opacity, long showAt) {
        Display display = host.getDisplay();
        if (display == null || display.getDisplayId() != Display.DEFAULT_DISPLAY ||
                display.getRotation() != Surface.ROTATION_0 || !host.hasWindowFocus()) return false;
        Point size = new Point();
        display.getRealSize(size);
        Rect clip = new Rect();
        if (!size.equals(screen) || !host.getLocalVisibleRect(clip)) return false;
        int[] origin = new int[2];
        host.getLocationOnScreen(origin);
        clip.offset(origin[0], origin[1]);
        if (!clip.intersect(0, 0, size.x, size.y) || !clip.contains(origin[0] + (int)x, origin[1] + (int)y))
            return false;
        current = new Contact(clip, origin, x, y, width, rgb, opacity, showAt);
        append(event);
        return true;
    }

    void append(MotionEvent event) {
        Contact contact = current;
        if (contact != null) contact.enqueue(event);
    }

    void cancel() {
        Contact contact = current;
        current = null;
        if (contact != null) {
            worker.removeCallbacks(contact);
            worker.post(contact::finish);
        }
    }

    void close() {
        cancel();
        worker.post(() -> {
            canvas = null;
            if (pixels != null) pixels.recycle();
            pixels = null;
            worker.removeCallbacks(dispose);
            worker.postDelayed(dispose, 1000);
        });
    }

    private void fail(Throwable error) {
        failed = true;
        Log.w(TAG, "S65 region preview unavailable, keeping EGL", error);
    }

    private final class Contact implements Runnable {
        final Rect clip;
        final int[] origin;
        final float width;
        final int color;
        final long showAt;
        final float[] pending = new float[MAX_POINTS * 2];
        final float[] drawing = new float[MAX_POINTS * 2];
        final Rect dirty = new Rect();
        final Runnable watchdog = this::checkDeadline;
        int count;
        volatile long lastEvent;
        volatile boolean finished;
        long deadline;
        float lastX, lastY;
        volatile int regions;

        Contact(Rect clip, int[] origin, float x, float y, float width, int rgb, float opacity, long showAt) {
            this.clip = clip;
            this.origin = origin;
            this.width = width;
            this.color = (rgb & 0xffffff) | (Math.round(opacity * 255) << 24);
            this.showAt = showAt;
            lastX = x + origin[0];
            lastY = y + origin[1];
        }

        void enqueue(MotionEvent event) {
            if (finished) return;
            lastEvent = event.getEventTime();
            synchronized (pending) {
                boolean post = count == 0;
                int history = event.getHistorySize();
                for (int i = Math.max(0, history - MAX_POINTS + 1); i < history; i++)
                    point(event.getHistoricalX(i), event.getHistoricalY(i));
                point(event.getX(), event.getY());
                // Coalesce only while a submission is queued. No extra 16 ms texture timer.
                if (post && count > 0) worker.postAtTime(this, Math.max(showAt, SystemClock.uptimeMillis()));
            }
        }

        private void point(float x, float y) {
            if (!Float.isFinite(x) || !Float.isFinite(y)) return;
            int i = Math.min(count, MAX_POINTS - 1) * 2;
            pending[i] = x + origin[0];
            pending[i+1] = y + origin[1];
            count = i/2 + 1;
        }

        private long expires() { return Math.min(deadline, lastEvent + IDLE_MS); }

        private void checkDeadline() {
            if (finished) return;
            long expires = expires();
            if (current != this || SystemClock.uptimeMillis() >= expires) {
                Log.w(TAG, "S65 region display released by watchdog");
                finish();
            } else worker.postAtTime(watchdog, expires);
        }

        @Override public void run() {
            if (finished || current != this || failed) { finish(); return; }
            int n;
            synchronized (pending) {
                n = count;
                System.arraycopy(pending, 0, drawing, 0, n * 2);
                count = 0;
            }
            try {
                if (owner != this) {
                    if (inUse() || SystemClock.uptimeMillis() >= lastEvent + IDLE_MS) { finish(); return; }
                    owner = this;
                    worker.removeCallbacks(dispose);
                    if (current != this) { finish(); return; }
                    brush.setStrokeWidth(width);
                    brush.setColor(color);
                    deadline = SystemClock.uptimeMillis() + MAX_HOLD_MS;
                    worker.postAtTime(watchdog, expires());
                    displayDriver.begin(screen.x, screen.y);
                }
                if (current != this || SystemClock.uptimeMillis() >= expires()) { finish(); return; }
                dirty.setEmpty();
                float margin = width * .5f + 2;
                int save = canvas.save();
                try {
                    canvas.clipRect(clip);
                    if (regions == 0) canvas.drawCircle(lastX, lastY, width * .5f, brush);
                    for (int i = 0; i < n * 2; i += 2) {
                        float x = drawing[i], y = drawing[i+1];
                        dirty.union((int)Math.floor(Math.min(x,lastX)-margin), (int)Math.floor(Math.min(y,lastY)-margin),
                                (int)Math.ceil(Math.max(x,lastX)+margin), (int)Math.ceil(Math.max(y,lastY)+margin));
                        canvas.drawLine(lastX, lastY, x, y, brush);
                        lastX = x;
                        lastY = y;
                    }
                } finally {
                    canvas.restoreToCount(save);
                }
                if (current == this && dirty.intersect(clip)) {
                    driver.refreshAccelerateDraw(dirty.left, dirty.top, dirty.width(), dirty.height(), pixels);
                    regions++;
                }
            } catch (RuntimeException | LinkageError | OutOfMemoryError error) {
                fail(error);
                finish();
            }
        }

        void finish() {
            if (finished) return;
            finished = true;
            worker.removeCallbacks(watchdog);
            worker.removeCallbacks(this);
            if (owner != this) return;
            try {
                displayDriver.end(pixels);
                Log.d(TAG, "S65 region ended, dirty regions=" + regions);
            } catch (RuntimeException | LinkageError | OutOfMemoryError error) {
                fail(error);
            } finally {
                owner = null;
                pixels.eraseColor(0);
            }
        }
    }
}
