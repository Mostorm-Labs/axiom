package dev.mostorm.axiom.xbh;

/** UI-thread retirement policy for one released overlay. */
final class InkPreviewHandoff {
    private static final int COMPOSITION_FRAMES = 2;
    private static final long MAX_WAIT_MS = 1000;
    private long generation;
    private long deadline;
    private long retireAt;
    private int holdMs;
    private int framesRemaining;

    void release(long generation, long now, boolean onLift, int holdMs) {
        this.generation = generation;
        this.holdMs = holdMs;
        deadline = now + MAX_WAIT_MS;
        retireAt = onLift ? now + holdMs : Long.MAX_VALUE;
        framesRemaining = 0;
    }

    boolean shouldRetire(long presented, long now) {
        if (generation == 0) return true;
        if (retireAt != Long.MAX_VALUE) return now >= retireAt;
        if (framesRemaining == 0) {
            if (Long.compareUnsigned(presented, generation) < 0) return now >= deadline;
            framesRemaining = COMPOSITION_FRAMES;
            return false;
        }
        if (--framesRemaining != 0) return false;
        retireAt = now + holdMs;
        return now >= retireAt;
    }
}
