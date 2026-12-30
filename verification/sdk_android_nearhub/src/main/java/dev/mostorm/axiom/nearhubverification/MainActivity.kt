package dev.mostorm.axiom.nearhubverification

import android.app.Activity
import android.os.Bundle
import android.os.Handler
import android.os.Looper
import android.util.Log
import dev.mostorm.axiom.AxiomAndroidSession
import dev.mostorm.axiom.AxiomCanvasView
import org.json.JSONArray
import org.json.JSONObject

class MainActivity : Activity() {
 private val handler=Handler(Looper.getMainLooper())
 private lateinit var canvas:AxiomCanvasView
 private lateinit var session:AxiomAndroidSession
 private val documentId="aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa"
 private val retryId="bbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbb"
 private val page by lazy { """{"version":1,"rows":[{"status":1,"data":{"id":"synthetic","name":"displayGraphics","x":0,"y":0,"width":100,"height":40,"item":{"id":0},"bgColor":"{\"placeIndex\":11}","lineColor":"{\"placeIndex\":0}"}}]}""".toByteArray(Charsets.UTF_8) }
 private fun fail(e:Throwable){Log.e("AxiomBinaryProbe","FAIL ${e.javaClass.simpleName}: ${e.message}");finish()}
 private fun options(restore:JSONObject?=null,id:String=documentId):String = JSONObject().put("documentId",id)
  .put("permission","localSingleUser").put("builtinFonts",false).apply{if(restore!=null)put("restore",restore)}.toString()
 private fun afterAttach(attempt:Int=0, work:()->Unit){
  try {val r=JSONObject(session.request("""{"command":"state"}"""));if(r.optBoolean("ok")){work();return}}
  catch(_:Exception){}
  if(attempt>600){fail(IllegalStateException("attach timeout"));return}
  handler.postDelayed({afterAttach(attempt+1,work)},50)
 }
 override fun onCreate(savedInstanceState:Bundle?){super.onCreate(savedInstanceState)
  try {canvas=AxiomCanvasView(this);setContentView(canvas);session=AxiomAndroidSession.create(this,options());canvas.setSession(session)
   afterAttach { importPage() }
  }catch(e:Throwable){fail(e)}
 }
 private fun verifyDefaultBudget(){
  val policy=JSONObject(session.request("""{"command":"diagnostics","action":"readCacheProfile"}""")).getJSONObject("value")
  check(policy.getString("profile")=="default")
  val limits=policy.getJSONObject("limits")
  val mib=1024L*1024
  check(limits.getLong("optionalBytes")==512*mib && limits.getLong("sharedBytes")==1536*mib &&
      limits.getLong("entryBytes")==64*mib)
 }
 private fun importPage(){try{
  verifyDefaultBudget()
  session.importLegacyJson(page,completion={ result ->
   result.fold(onSuccess={report -> try {check(report.getInt("converted")==1); verifySnapshot()}catch(e:Throwable){fail(e)}},onFailure={fail(it)})
  })
 }catch(e:Throwable){fail(e)}}
 private fun verifySnapshot(){
  val state=JSONObject(session.request("""{"command":"state"}""")).getJSONObject("value");check(state.getInt("objects")==1)
  val frontier=JSONArray(listOf(8,1,16,1,24,1));val request=JSONObject().put("command","snapshot").put("generation",state.getString("generation")).put("documentRevision","1").put("recoveryFrontier",frontier).toString()
  val direct=session.requestBinary(request);val meta=JSONObject(direct.json);check(meta.getBoolean("ok")&&!meta.has("bytes")&&direct.bytes.isNotEmpty())
  val old=JSONObject(session.request(request));check(old.getBoolean("ok")&&old.getJSONArray("bytes").length()==direct.bytes.size)
  val oldBytes=old.getJSONArray("bytes");for(i in direct.bytes.indices)check((direct.bytes[i].toInt() and 255)==oldBytes.getInt(i))
  check(old.getJSONArray("checkpointDigest").toString()==meta.getJSONArray("checkpointDigest").toString())
  val restore=JSONObject().put("documentRevision","1").put("recoveryFrontier",frontier).put("checkpointDigest",meta.getJSONArray("checkpointDigest")).put("resourceBinding","1")
  session.close();session=AxiomAndroidSession.create(this,options(restore),direct.bytes);canvas.setSession(session)
  afterAttach { try{val restored=JSONObject(session.request("""{"command":"state"}""")).getJSONObject("value");check(restored.getInt("objects")==1)
    verifyDefaultBudget()
    var rejected=false;try{session.beginLegacyImport()}catch(_:IllegalStateException){rejected=true};check(rejected)
    session.close();verifyCancel()
   }catch(e:Throwable){fail(e)} }
 }
 private fun verifyCancel(){
  session=AxiomAndroidSession.create(this,options(id=retryId));canvas.setSession(session)
  afterAttach { try{
    val importer=session.beginLegacyImport();importer.cancel()
    val blocked=session.requestBinary("""{"command":"snapshot","generation":"0","documentRevision":"1","recoveryFrontier":[8,1,16,1,24,1]}""")
    check(!JSONObject(blocked.json).getBoolean("ok") && blocked.bytes.isEmpty())
    session.close();session=AxiomAndroidSession.create(this,options(id=retryId));canvas.setSession(session)
    afterAttach {try{session.importLegacyJson(page,completion={result->
      result.fold(onSuccess={report->try{check(report.getInt("converted")==1);session.close();verifyLarge()
      }catch(e:Throwable){fail(e)}},onFailure={fail(it)})
    })}catch(e:Throwable){fail(e)}}
   }catch(e:Throwable){fail(e)} }
 }
 private fun verifyLarge(){
  val largeId="cccccccccccccccccccccccccccccccc"
  session=AxiomAndroidSession.create(this,options(id=largeId));canvas.setSession(session)
  afterAttach {try{
    val rows=JSONArray()
    for(i in 0 until 1000){val data=JSONObject().put("id","shape-$i").put("name","displayGraphics")
      .put("x",i%40*15).put("y",i/40*15).put("width",10).put("height",10).put("item",JSONObject().put("id",0))
      .put("bgColor", "{\"placeIndex\":11}").put("lineColor", "{\"placeIndex\":0}")
      rows.put(JSONObject().put("status",1).put("data",data))}
    val input=JSONObject().put("version",1).put("rows",rows).toString().toByteArray(Charsets.UTF_8)
    session.importLegacyJson(input,completion={result->result.fold(onSuccess={report->try{
      check(report.getInt("converted")==1000)
      val state=JSONObject(session.request("""{"command":"state"}""")).getJSONObject("value")
      check(state.getInt("objects")==1000)
      val frontier=JSONArray(listOf(8,1,16,1,24,1));val req=JSONObject().put("command","snapshot")
        .put("generation",state.getString("generation")).put("documentRevision","1").put("recoveryFrontier",frontier).toString()
      val saved=session.requestBinary(req);val meta=JSONObject(saved.json);check(meta.getBoolean("ok") && saved.bytes.isNotEmpty())
      val restore=JSONObject().put("documentRevision","1").put("recoveryFrontier",frontier)
        .put("checkpointDigest",meta.getJSONArray("checkpointDigest")).put("resourceBinding","1")
      session.close();session=AxiomAndroidSession.create(this,options(restore,largeId),saved.bytes);canvas.setSession(session)
      afterAttach {try{check(JSONObject(session.request("""{"command":"state"}""")).getJSONObject("value").getInt("objects")==1000)
        session.close();Log.i("AxiomBinaryProbe","PASS import=1 binarySnapshotMatchesLegacy=true reload=1 duplicateRejected=true cancelRetry=true large1000=true");finish()
      }catch(e:Throwable){fail(e)}}
    }catch(e:Throwable){fail(e)}},onFailure={fail(it)})})
   }catch(e:Throwable){fail(e)} }
 }
}
