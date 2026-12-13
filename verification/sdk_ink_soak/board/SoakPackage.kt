package com.axiomsdkconsumer

import android.os.Debug
import android.os.Process
import android.view.WindowManager
import com.facebook.react.ReactPackage
import com.facebook.react.bridge.*
import com.facebook.react.uimanager.ViewManager
import java.io.File

// Test host only. No document or SDK internals cross the evidence bridge.
class SoakPackage : ReactPackage {
    override fun createNativeModules(context: ReactApplicationContext): List<NativeModule> =
        listOf(SoakEvidence(context))
    override fun createViewManagers(context: ReactApplicationContext): List<ViewManager<*, *>> = emptyList()
}

class SoakEvidence(private val context: ReactApplicationContext) : ReactContextBaseJavaModule(context) {
    private var output: File? = null
    override fun getName() = "SoakEvidence"

    @ReactMethod fun config(promise: Promise) {
        val activity = context.currentActivity
        val spec = activity?.intent?.getStringExtra("soak")
        if (activity == null || spec == null || !Regex("[a-f0-9]{16}:[0-9]+:[0-9]+:[a-z]+(?::[a-z]+)?").matches(spec)) {
            promise.reject("NO_CONFIG", "Launch through run.py")
            return
        }
        val file = File(context.filesDir, spec.substringBefore(':') + ".jsonl")
        if (!file.createNewFile()) {
            promise.reject("EXISTS", "Run already exists")
            return
        }
        output = file
        activity.runOnUiThread { activity.window.addFlags(WindowManager.LayoutParams.FLAG_KEEP_SCREEN_ON) }
        promise.resolve(spec)
    }

    @ReactMethod fun record(line: String, terminal: Boolean, promise: Promise) {
        try {
            checkNotNull(output).appendText(line + "\n")
            if (terminal) {
                val activity = context.currentActivity
                activity?.runOnUiThread { activity.window.clearFlags(WindowManager.LayoutParams.FLAG_KEEP_SCREEN_ON) }
            }
            promise.resolve(true)
        } catch (error: Exception) {
            promise.reject("WRITE", error)
        }
    }

    @ReactMethod fun metrics(promise: Promise) {
        val data = Arguments.createMap()
        data.putDouble("memoryKB", Debug.getPss().toDouble())
        data.putInt("threads", File("/proc/self/task").list()?.size ?: -1)
        data.putDouble("cpuMs", Process.getElapsedCpuTime().toDouble())
        promise.resolve(data)
    }
}
