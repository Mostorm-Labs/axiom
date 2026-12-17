package com.axiomsdkconsumer

import android.content.Context
import com.facebook.react.BaseReactPackage
import com.facebook.react.bridge.NativeModule
import com.facebook.react.bridge.ReactApplicationContext
import com.facebook.react.bridge.ReactContextBaseJavaModule
import com.facebook.react.bridge.ReactMethod
import com.facebook.react.module.model.ReactModuleInfo
import com.facebook.react.module.model.ReactModuleInfoProvider

private const val MODULE = "AxiomDemoPreferences"

// Only the Demo owns these settings. No board or SDK data goes into this file.
private class DemoPreferences(context: ReactApplicationContext) : ReactContextBaseJavaModule(context) {
  private val prefs = context.getSharedPreferences("editor", Context.MODE_PRIVATE)

  override fun getName() = MODULE
  override fun getConstants(): Map<String, Any> = mapOf("initial" to (prefs.getString("settings", null) ?: "{}"))

  @ReactMethod
  fun save(value: String) {
    prefs.edit().putString("settings", value).apply()
  }
}

class DemoPreferencesPackage : BaseReactPackage() {
  override fun getModule(name: String, context: ReactApplicationContext): NativeModule? =
      if (name == MODULE) DemoPreferences(context) else null

  override fun getReactModuleInfoProvider() = ReactModuleInfoProvider {
    mapOf(MODULE to ReactModuleInfo(MODULE, DemoPreferences::class.java.name, false, false, false, false))
  }
}
