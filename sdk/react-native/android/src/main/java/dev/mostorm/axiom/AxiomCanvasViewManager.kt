package dev.mostorm.axiom
import android.graphics.Bitmap
import android.view.PointerIcon
import com.facebook.react.bridge.ReadableArray
import com.facebook.react.uimanager.SimpleViewManager
import com.facebook.react.uimanager.ThemedReactContext
import com.facebook.react.uimanager.annotations.ReactProp
class AxiomCanvasViewManager: SimpleViewManager<AxiomCanvasView>() {
 override fun getName()="AxiomCanvasView"
 override fun createViewInstance(context: ThemedReactContext)=AxiomCanvasView(context)
 @ReactProp(name="mouseCursorPixels") fun cursor(view: AxiomCanvasView, pixels: ReadableArray?) {
   if(pixels==null || pixels.size()!=1026) { view.pointerIcon=null; return }
   val x=pixels.getInt(0)
   val y=pixels.getInt(1)
   if(x !in 0..31 || y !in 0..31) { view.pointerIcon=null; return }
   val colors=IntArray(1024){pixels.getInt(it+2)}
   val bitmap=Bitmap.createBitmap(colors,32,32,Bitmap.Config.ARGB_8888)
   val size=(32*view.resources.displayMetrics.density).toInt()
   view.pointerIcon=PointerIcon.create(Bitmap.createScaledBitmap(bitmap,size,size,true),x*size/32f,y*size/32f)
 }
 @ReactProp(name="sessionToken") fun token(view: AxiomCanvasView, value: String?) {
   val context = (view.context as ThemedReactContext).reactApplicationContext
   view.setSession(value?.let { context.getNativeModule(AxiomNativeModule::class.java)?.resolve(it) })
 }
 override fun onDropViewInstance(view: AxiomCanvasView){view.setSession(null);super.onDropViewInstance(view)}
}
