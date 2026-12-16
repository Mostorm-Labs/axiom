package dev.mostorm.axiom.xbh;

public final class InkPreviewHandoffTest {
    private static void expect(boolean condition, String reason) {
        if (!condition) throw new AssertionError(reason);
    }

    public static void main(String[] args) {
        var first = new InkPreviewHandoff();
        var second = new InkPreviewHandoff();

        first.release(41, 10, false, 40);
        second.release(42, 11, false, 0);
        expect(!first.shouldRetire(40, 17), "older frame must not clear first stroke");
        expect(!first.shouldRetire(41, 32), "leave time for composition of the submitted buffer");
        expect(!first.shouldRetire(41, 49), "keep the preview through the next frame");
        expect(!first.shouldRetire(41, 66), "hold starts after the compositor grace frames");
        expect(!second.shouldRetire(41, 66), "retiring stroke one must not clear stroke two");
        expect(first.shouldRetire(41, 106), "stroke one retires after its hold");
        expect(!second.shouldRetire(42, 108), "stroke two awaits its own composition boundary");
        expect(!second.shouldRetire(42, 124), "keep stroke two through the next frame");
        expect(second.shouldRetire(42, 140), "stroke two retires independently");

        var cancelled = new InkPreviewHandoff();
        cancelled.release(0, 100, false, 0);
        expect(cancelled.shouldRetire(0, 100), "no committed stroke must not leave a ghost");
        var lift = new InkPreviewHandoff();
        lift.release(80, 150, true, 20);
        expect(!lift.shouldRetire(0, 169), "on-lift mode honors its hold");
        expect(lift.shouldRetire(0, 170), "on-lift mode is independent of EGL");
        lift.release(81, 200, true, 1000);
        expect(!lift.shouldRetire(81, 1199) && lift.shouldRetire(81, 1200), "one-second hold from lift");
        var missingFrame = new InkPreviewHandoff();
        missingFrame.release(81, 20, false, 0);
        expect(missingFrame.shouldRetire(80, 1020), "a stalled renderer cannot strand an overlay");
        var wide = new InkPreviewHandoff();
        wide.release(Long.MIN_VALUE, 20, false, 0);
        expect(!wide.shouldRetire(Long.MAX_VALUE, 27), "generation ordering is unsigned");
        var lateFrame = new InkPreviewHandoff();
        lateFrame.release(81, 0, false, 1000);
        expect(!lateFrame.shouldRetire(81, 995), "a late frame still requires the compositor grace frames");
        expect(!lateFrame.shouldRetire(0, 1011), "the grace period survives the deadline and a missed frame receipt");
        expect(!lateFrame.shouldRetire(81, 1027), "the full hold starts after the grace period");
        expect(!lateFrame.shouldRetire(81, 2026), "renderer timeout must not shorten a confirmed hold");
        expect(lateFrame.shouldRetire(81, 2027), "late frame retires when its hold ends");
        System.out.println("S65 handoff timing passed");
    }
}
