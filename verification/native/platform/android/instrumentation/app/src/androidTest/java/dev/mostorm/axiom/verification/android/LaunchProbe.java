package dev.mostorm.axiom.verification.android;

import java.util.concurrent.ExecutionException;
import java.util.concurrent.FutureTask;
import java.util.concurrent.TimeUnit;
import java.util.concurrent.TimeoutException;
import java.util.function.Function;
import java.util.function.Predicate;

/** Lifecycle callbacks and the readiness check run on the UI thread. Only await runs off it. */
final class LaunchProbe<T> {
  private final String launch;
  private final FutureTask<String> result;
  private T resumed;

  LaunchProbe(String launch, Function<T, String> probe) {
    this.launch = launch;
    result = new FutureTask<>(() -> probe.apply(resumed));
  }

  void resume(T host, String id) {
    resumed = launch.equals(id) ? host : null;
  }

  void inactive(T host) {
    if (resumed == host) resumed = null;
  }

  boolean check(Predicate<T> ready) {
    if (!result.isDone() && resumed != null && ready.test(resumed)) result.run();
    return result.isDone();
  }

  String await(long seconds) throws InterruptedException, ExecutionException, TimeoutException {
    try {
      return result.get(seconds, TimeUnit.SECONDS);
    } finally {
      result.cancel(false); // Disarm any pending UI callback on timeout or interruption.
    }
  }
}
