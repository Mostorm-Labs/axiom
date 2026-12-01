package com.xbh.whiteboard;

import android.graphics.Bitmap;
import android.view.Surface;

/** JNI names match the library built into the supported display firmware. */
public final class AccelerateDraw {
    public native String getVersion();
    public native void refreshSurface(Surface surface, Bitmap frame);
}
