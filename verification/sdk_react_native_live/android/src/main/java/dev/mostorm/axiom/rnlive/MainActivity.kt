package dev.mostorm.axiom.rnlive
import android.app.Activity
import android.os.Bundle
import com.facebook.react.ReactHost
import com.facebook.react.defaults.DefaultReactHost.getDefaultReactHost
import com.facebook.react.defaults.DefaultNewArchitectureEntryPoint
import com.facebook.react.interfaces.fabric.ReactSurface
import com.facebook.react.shell.MainReactPackage
import com.facebook.soloader.SoLoader
import com.facebook.react.soloader.OpenSourceMergedSoMapping
import dev.mostorm.axiom.AxiomPackage
class MainActivity:Activity(){
 private lateinit var host:ReactHost
 private lateinit var surface:ReactSurface
 override fun onCreate(state:Bundle?){super.onCreate(state)
  SoLoader.init(applicationContext,OpenSourceMergedSoMapping)
  DefaultNewArchitectureEntryPoint.load()
  host=getDefaultReactHost(applicationContext,listOf(MainReactPackage(),AxiomPackage()),useDevSupport=false)
  surface=host.createSurface(this,"RNProbe",null)
  setContentView(surface.view);host.onHostResume(this);surface.start()
 }
 override fun onPause(){if(::host.isInitialized)host.onHostPause(this);super.onPause()}
 override fun onDestroy(){if(::surface.isInitialized)surface.stop();if(::host.isInitialized)host.onHostDestroy(this);super.onDestroy()}
}
