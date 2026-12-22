package dev.mostorm.axiom.nearhubverification
import android.app.Activity
import android.os.Bundle
import android.os.Handler
import android.os.Looper
import android.util.Log
import com.facebook.react.bridge.*
import dev.mostorm.axiom.*
import org.json.JSONObject

class MainActivity : Activity() {
 private lateinit var module:AxiomNativeModule
 private lateinit var canvas:AxiomCanvasView
 private lateinit var token:String
 private val h=Handler(Looper.getMainLooper())
 private val empty=JavaOnlyArray()
 private val doc="aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa"
 private val page="""{"version":1,"rows":[{"status":1,"data":{"id":"synthetic","name":"displayGraphics","x":0,"y":0,"width":100,"height":40,"item":{"id":0},"bgColor":"{\"placeIndex\":11}","lineColor":"{\"placeIndex\":0}"}}]}"""
 private fun err(s:Any?){Log.e("AxiomRNProbe","FAIL $s");finish()}
 private fun promise(ok:(Any?)->Unit)=PromiseImpl(Callback { a -> try {ok(a.firstOrNull())}catch(e:Throwable){err(e)} },Callback { a -> err(a.joinToString()) })
 private fun bytes(s:String):JavaOnlyArray=JavaOnlyArray().apply{s.toByteArray().forEach{pushInt(it.toInt() and 255)}}
 private fun call(action:Int, data:String="", done:(JSONObject)->Unit) { module.importLegacyJson(token,action.toDouble(),bytes(data),"",promise{v->val j=JSONObject(v as String);check(j.getBoolean("ok")){j.toString()};done(j)}) }
 override fun onCreate(savedInstanceState:Bundle?){super.onCreate(savedInstanceState);try{
  module=AxiomNativeModule(BridgeReactContext(this));canvas=AxiomCanvasView(this);setContentView(canvas)
  module.createSession("""{"documentId":"$doc","permission":"localSingleUser","builtinFonts":false}""",empty,promise{ v ->
   token=v as String
   val method=module.javaClass.methods.first{it.name.startsWith("resolve$")}; val session=method.invoke(module,token) as AxiomAndroidSession
   canvas.setSession(session);h.postDelayed({call(0,page){waitForCompletion(0)}},300)
  })
 }catch(e:Throwable){err(e)}}
 private fun waitForCompletion(n:Int){if(n>1000){err("timeout");return};call(4){p->when(p.optString("phase")){
  "completed"->{check(p.getJSONObject("report").getInt("converted")==1);module.request(token,"""{"command":"state"}""",empty,promise { v->check(JSONObject(v as String).getJSONObject("value").getInt("objects")==1);module.close(token,promise{Log.i("AxiomRNProbe","PASS nativeModuleOnce=true progress=true canvas=true objects=1; no JS runtime");finish()})})}
  "failed","cancelled"->err(p.toString())
  else->h.postDelayed({waitForCompletion(n+1)},10)
 }}}
}
