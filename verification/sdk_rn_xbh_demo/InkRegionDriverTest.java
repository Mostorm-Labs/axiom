package dev.mostorm.axiom.xbh;

/** Reproduce the S65 firmware contract without taking over a physical display. */
public final class InkRegionDriverTest {
    private static final Object BITMAP = new Object();

    private static final class Fake extends InkRegionDriver<Object> {
        final StringBuilder calls = new StringBuilder();
        boolean isDrawing, held, throwOnStart;
        int rejections;

        @Override void init(int width, int height) { calls.append('I'); }
        @Override void start() {
            calls.append('S');
            held = isDrawing = true;
            if (throwOnStart) throw new IllegalStateException("partially started");
        }
        @Override void finishDrawing(Object bitmap) {
            if (bitmap != BITMAP) throw new AssertionError("wrong bitmap");
            calls.append('F');
            isDrawing = false;
        }
        @Override boolean stop() {
            calls.append('U');
            if (isDrawing || rejections-- > 0) return false;
            held = false;
            return true;
        }
        @Override void deinit() {
            if (held) throw new AssertionError("destroyed while locked");
            calls.append('D');
        }

        void expect(String sequence) {
            if (!sequence.contentEquals(calls)) throw new AssertionError(calls + " != " + sequence);
        }
    }

    private static void stroke(Fake driver) {
        try { driver.begin(3840, 2160); } finally { driver.end(BITMAP); }
    }

    public static void main(String[] args) {
        Fake driver = new Fake();
        driver.begin(3840, 2160);
        driver.disposeIfIdle();
        driver.expect("IS");
        driver.end(BITMAP);
        driver.end(BITMAP);
        stroke(driver);
        driver.expect("ISFUFSFUF");
        driver.disposeIfIdle();
        driver.disposeIfIdle();
        driver.expect("ISFUFSFUFD");

        Fake partial = new Fake();
        partial.throwOnStart = true;
        try { stroke(partial); throw new AssertionError(); } catch (IllegalStateException expected) {}
        partial.expect("ISFUF");
        if (partial.held) throw new AssertionError("failed start stranded a lock");

        Fake retry = new Fake();
        retry.rejections = 1;
        stroke(retry);
        retry.expect("ISFUFFUF");
        if (retry.failed() || retry.held) throw new AssertionError("bounded retry did not release");

        Fake rejected = new Fake();
        rejected.rejections = 2;
        try { stroke(rejected); throw new AssertionError(); } catch (IllegalStateException expected) {}
        if (!rejected.failed()) throw new AssertionError("should reject further acquisitions");
        try { stroke(rejected); throw new AssertionError(); } catch (IllegalStateException expected) {}
        rejected.disposeIfIdle();
        rejected.expect("ISFUFFUF");
        System.out.println("S65 display driver release sequencing passed");
    }
}
