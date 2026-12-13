package dev.mostorm.axiom.inksoak;

import android.app.Activity;
import android.os.Bundle;

// An opaque, app-local activity covers the board without opening other apps.
public final class PauseActivity extends Activity {
    @Override protected void onCreate(Bundle saved) {
        super.onCreate(saved);
        getWindow().getDecorView().postDelayed(this::finish, 600);
    }
}
