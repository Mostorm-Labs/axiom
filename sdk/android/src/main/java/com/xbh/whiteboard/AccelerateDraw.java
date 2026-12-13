package com.xbh.whiteboard;

import android.graphics.Bitmap;
import android.view.Surface;

/** JNI names match the library built into the supported display firmware. */
public final class AccelerateDraw {
    public native String getVersion();
    public native void refreshSurface(Surface surface, Bitmap frame);
    public native void accelerateInit(int width, int height);
    public native void startAccelerateDraw();
    public native void refreshAccelerateDraw(int x, int y, int width, int height, Bitmap frame);
    public native boolean stopAccelerateDraw();
    public native void accelerateDeInit();
}
