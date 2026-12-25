package dev.mostorm.axiom.verification.android;

import java.util.ArrayList;
import java.util.List;
import java.util.concurrent.ExecutionException;
import java.util.concurrent.TimeoutException;

/** Host regression for the actual one-shot probe, independent of emulator scheduling. */
public final class LaunchProbeTest {
  public static void main(String[] args) throws Exception {
    List<Object> calls = new ArrayList<>();
    Object destroyed = new Object();
    Object replacement = new Object();
    LaunchProbe<Object> probe = new LaunchProbe<>("launch", host -> {
      calls.add(host);
      return "snapshot";
    });
    probe.resume(destroyed, "launch");
    assert !probe.check(host -> false); // no Surface yet
    probe.inactive(destroyed);
    assert !probe.check(host -> true);
    probe.resume(new Object(), "other");
    assert !probe.check(host -> true);
    probe.resume(replacement, "launch");
    probe.inactive(destroyed); // late destruction must not invalidate the replacement
    assert probe.check(host -> true);
    assert probe.check(host -> true);
    assert probe.await(1).equals("snapshot");
    assert calls.size() == 1 && calls.get(0) == replacement;

    LaunchProbe<Object> expired = new LaunchProbe<>("launch", host -> {
      calls.add(host);
      return "late";
    });
    expired.resume(destroyed, "launch");
    expired.inactive(destroyed);
    try {
      expired.await(0);
      throw new AssertionError("lost Activity succeeded");
    } catch (TimeoutException expected) {
      expired.resume(replacement, "launch");
      assert expired.check(host -> true) && calls.size() == 1;
    }

    IllegalStateException failure = new IllegalStateException("real failure");
    LaunchProbe<Object> failed = new LaunchProbe<>("launch", host -> {
      calls.add(host);
      throw failure;
    });
    failed.resume(replacement, "launch");
    assert failed.check(host -> true);
    failed.resume(new Object(), "launch");
    assert failed.check(host -> true);
    try {
      failed.await(1);
      throw new AssertionError("failure was swallowed");
    } catch (ExecutionException expected) {
      assert expected.getCause() == failure && calls.size() == 2;
    }
  }
}
