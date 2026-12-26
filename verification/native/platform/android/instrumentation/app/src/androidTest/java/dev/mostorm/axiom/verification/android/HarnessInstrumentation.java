package dev.mostorm.axiom.verification.android;

import android.app.Activity;
import android.app.Instrumentation;
import android.content.Intent;
import android.os.Bundle;
import android.os.Handler;
import android.os.Looper;

import java.util.UUID;
import java.util.concurrent.ExecutionException;
import java.util.concurrent.TimeoutException;

public final class HarnessInstrumentation extends Instrumentation {
  private static final String LAUNCH = "axiom.harness.launch";
  private final String launch = UUID.randomUUID().toString();
  private final LaunchProbe<Activity> probe = new LaunchProbe<>(launch, activity -> {
    String snapshot = ((HarnessActivity) activity).runDeterministicProbe();
    activity.finish();
    return snapshot;
  });

  // A relaunch keeps the intent but replaces the Activity and its native scope.
  @Override public void callActivityOnResume(Activity activity) {
    super.callActivityOnResume(activity);
    if (activity instanceof HarnessActivity) {
      probe.resume(activity, activity.getIntent().getStringExtra(LAUNCH));
    }
  }

  @Override public void callActivityOnPause(Activity activity) {
    probe.inactive(activity);
    super.callActivityOnPause(activity);
  }

  @Override public void callActivityOnDestroy(Activity activity) {
    probe.inactive(activity);
    super.callActivityOnDestroy(activity);
  }

  @Override
  public void onCreate(Bundle arguments) {
    super.onCreate(arguments);
    start();
  }

  @Override
  public void onStart() {
    Bundle result = new Bundle();
    try {
      Intent intent = new Intent(getTargetContext(), HarnessActivity.class);
      intent.addFlags(Intent.FLAG_ACTIVITY_NEW_TASK);
      intent.putExtra(LAUNCH, launch);
      getTargetContext().startActivity(intent);
      Handler ui = new Handler(Looper.getMainLooper());
      Runnable readiness = new Runnable() {
        @Override public void run() {
          if (!probe.check(activity -> ((HarnessActivity) activity).isProbeReady())) {
            ui.postDelayed(this, 16);
          }
        }
      };
      ui.post(readiness);
      String snapshot;
      try {
        snapshot = probe.await(30);
      } catch (TimeoutException timeout) {
        throw new IllegalStateException("Android harness timed out awaiting a resumed Surface and probe");
      } finally {
        ui.removeCallbacks(readiness);
      }
      if (!snapshot.contains("\"surfaceGeneration\":") ||
          snapshot.contains("\"surfaceGeneration\":1,") ||
          !snapshot.contains("\"deviceGeneration\":2") ||
          !snapshot.contains("\"documentAttached\":true") ||
          !snapshot.contains("\"pointerBatchCount\":3")) {
        throw new IllegalStateException("Android adapter snapshot mismatch: " + snapshot);
      }
      result.putString("status", "HARNESS_STARTED");
      result.putString("snapshot", snapshot);
      finish(Activity.RESULT_OK, result);
    } catch (Throwable failure) {
      result.putString("status", "HARNESS_FAILED");
      Throwable cause = failure instanceof ExecutionException ? failure.getCause() : failure;
      result.putString("error", cause.toString());
      finish(Activity.RESULT_CANCELED, result);
    }
  }
}
