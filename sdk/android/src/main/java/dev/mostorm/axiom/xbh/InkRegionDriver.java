package dev.mostorm.axiom.xbh;

/** Process-wide S65 driver lifecycle. Called only on the serialized preview worker. */
abstract class InkRegionDriver<B> {
    private boolean initialized, drawing, failed;
    private int width, height;

    abstract void init(int w, int h);
    abstract void start();
    abstract void finishDrawing(B bitmap);
    abstract boolean stop();
    abstract void deinit();

    final void begin(int w, int h) {
        if (failed || drawing) throw new IllegalStateException("Region driver is unavailable");
        if (!initialized) {
            init(w, h);
            initialized = true;
            width = w;
            height = h;
        } else if (width != w || height != h) {
            throw new IllegalStateException("Display dimensions changed");
        }
        // Pair even a partially failed start with an unlock attempt.
        drawing = true;
        start();
    }

    final void end(B bitmap) {
        if (!drawing) return;
        drawing = false;
        // AML311D2 keeps isDrawing set until refreshSurface(null, bitmap).
        // While it is set stopAccelerateDraw returns false without requesting an unlock.
        failed = true;
        for (int attempt = 0; attempt < 2; ++attempt) {
            boolean accepted;
            try {
                finishDrawing(bitmap);
            } finally {
                try {
                    accepted = stop();
                } finally {
                    finishDrawing(bitmap);
                }
            }
            if (accepted) {
                failed = false;
                return;
            }
        }
        throw new IllegalStateException("S65 rejected display unlock");
    }

    final boolean failed() { return failed; }

    final void disposeIfIdle() {
        if (initialized && !drawing && !failed) {
            deinit();
            initialized = false;
        }
    }
}
