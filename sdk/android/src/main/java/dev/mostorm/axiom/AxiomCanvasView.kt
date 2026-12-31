package dev.mostorm.axiom

import android.content.Context
import android.graphics.Bitmap
import android.graphics.Canvas
import android.graphics.Color
import android.graphics.Paint
import android.graphics.Path
import android.view.PointerIcon
import android.graphics.PixelFormat
import android.view.Choreographer
import android.view.MotionEvent
import kotlin.math.cos
import kotlin.math.sin
import kotlin.math.sqrt
import android.view.Surface
import android.view.SurfaceHolder
import android.view.SurfaceView
import android.widget.FrameLayout
import dev.mostorm.axiom.xbh.InkPreviewSession

class AxiomCanvasView(context: Context): FrameLayout(context), Choreographer.FrameCallback {
  private val canonical=SurfaceView(context)
  private val preview=SurfaceView(context)
  private var canonicalSurface: Surface?=null
  private var previewSurface: Surface?=null
  private var generation=0L
  private var session: AxiomAndroidSession? = null
  private var token=""
  private var running=false
  private var boundWidth=0
  private var boundHeight=0
  private var inkSession: InkPreviewSession? = null
  private val inkFeedback by lazy { LongArray(3) }
  private val inkStyle by lazy { FloatArray(5) }
  companion object { init { System.loadLibrary("axiom_android_jni") } }
  private external fun attach(token: String, canonical: Surface, preview: Surface, width: Float, height: Float, dpr: Float): Long
  private external fun detach(token: String, generation: Long): Boolean
  private external fun resize(token: String, generation: Long, width: Float, height: Float, dpr: Float): Boolean
  private external fun frame(token: String, generation: Long): Boolean
  private external fun input(token: String, generation: Long, pointer: Long, times: LongArray, values: FloatArray, phase: Int, tool: Int, pressure: Boolean): Boolean
  private external fun inkFrame(token: String, generation: Long, coveredPointer: Long): Long
  private external fun inkInput(token: String, generation: Long, pointer: Long, times: LongArray,
    values: FloatArray, phase: Int, tool: Int, pressure: Boolean, readStyle: Boolean,
    feedback: LongArray, style: FloatArray): Boolean

  init {
    addView(canonical,LayoutParams(LayoutParams.MATCH_PARENT,LayoutParams.MATCH_PARENT))
    preview.setZOrderMediaOverlay(true);preview.holder.setFormat(PixelFormat.TRANSLUCENT)
    addView(preview,LayoutParams(LayoutParams.MATCH_PARENT,LayoutParams.MATCH_PARENT))
    fun listen(view: SurfaceView, isPreview: Boolean) {
      view.holder.addCallback(object: SurfaceHolder.Callback {
        override fun surfaceCreated(holder: SurfaceHolder) { if(isPreview)previewSurface=holder.surface else canonicalSurface=holder.surface; bind() }
        override fun surfaceChanged(holder: SurfaceHolder, format: Int, width: Int, height: Int) { bind() }
        override fun surfaceDestroyed(holder: SurfaceHolder) { releaseSurface();if(isPreview)previewSurface=null else canonicalSurface=null }
      })
    }
    listen(canonical,false);listen(preview,true)
  }
  /** Bind the session on the Android main thread. Passing null releases only the attachment. */
  fun setSession(value: AxiomAndroidSession?) {
    check(android.os.Looper.myLooper() == android.os.Looper.getMainLooper()) { "WRONG_THREAD" }
    value?.ensureOpen()
    if (value === session) return
    releaseSurface()
    session = value
    token = value?.token ?: ""
    bind()
  }

  @JvmSynthetic internal fun onSessionClosed(owner: AxiomAndroidSession) {
    if (session !== owner) return
    generation = 0L // Native close already released this attachment.
    setSession(null)
  }
  private fun bind() {
    val owner=session?:return
    val a=canonicalSurface?:return;val b=previewSurface?:return
    if(token.isEmpty()||width<=0||height<=0||!a.isValid||!b.isValid)return
    val d=resources.displayMetrics.density
    if(generation==0L) {
      generation=attach(token,a,b,width/d,height/d,d)
      if (generation != 0L) {
        inkSession = owner.bind(this)
      }
    } else if(width!=boundWidth||height!=boundHeight) {
      inkSession?.resize()
      resize(token,generation,width/d,height/d,d)
    }
    boundWidth=width;boundHeight=height
    if(generation!=0L&&!running){running=true;Choreographer.getInstance().postFrameCallback(this)}
  }
  private fun releaseSurface() {
    session?.unbind(this)
    inkSession = null
    if(generation!=0L)detach(token,generation)
    generation=0;boundWidth=0;boundHeight=0;running=false
    Choreographer.getInstance().removeFrameCallback(this)
  }
  override fun onAttachedToWindow() { super.onAttachedToWindow();bind() }
  override fun onDetachedFromWindow() { releaseSurface();super.onDetachedFromWindow() }
  override fun onSizeChanged(w: Int,h: Int,oldw: Int,oldh: Int) { super.onSizeChanged(w,h,oldw,oldh);bind() }
  override fun onWindowFocusChanged(hasWindowFocus: Boolean) {
    super.onWindowFocusChanged(hasWindowFocus)
    if (!hasWindowFocus) inkSession?.cancel()
  }
  override fun onWindowVisibilityChanged(visibility: Int) {
    super.onWindowVisibilityChanged(visibility)
    if (visibility != VISIBLE) inkSession?.cancel()
  }
  override fun doFrame(time: Long) {
    if (!running || generation == 0L) return
    val ink = inkSession
    val covered = ink?.coveredRoundPointer() ?: 0L
    if (ink != null && (covered != 0L || ink.hasReleasedStrokes())) ink.onFrame(inkFrame(token, generation, covered))
    else {
      frame(token, generation)
      ink?.onFrame(0)
    }
    Choreographer.getInstance().postFrameCallback(this)
  }
  private external fun hoverCursor(token: String, generation: Long, x: Float, y: Float): Int
  private val turnCursors = mutableMapOf<Int, PointerIcon>()
  private fun turnCursor(code: Int): PointerIcon {
    val d = resources.displayMetrics.density
    val size = (32*d).toInt()
    val bitmap = Bitmap.createBitmap(size, size, Bitmap.Config.ARGB_8888)
    val canvas = Canvas(bitmap)
    canvas.scale(d,d)
    // Start with the upper-right corner. The cursor codes start facing east.
    canvas.rotate(45f*((code-4)%8),16f,16f)
    val path = Path().apply {
      moveTo(5f,11f)
      lineTo(10f,11f)
      arcTo(-1f,11f,21f,33f,-90f,90f,false)
      lineTo(21f,27f)
      moveTo(9f,7f); lineTo(5f,11f); lineTo(9f,15f)
      moveTo(17f,23f); lineTo(21f,27f); lineTo(25f,23f)
    }
    val paint = Paint(Paint.ANTI_ALIAS_FLAG).apply {
      style=Paint.Style.STROKE
      strokeJoin=Paint.Join.ROUND
      strokeCap=Paint.Cap.ROUND
    }
    paint.color=Color.WHITE
    paint.strokeWidth=4f
    canvas.drawPath(path, paint)
    paint.color=Color.BLACK
    paint.strokeWidth=2f
    canvas.drawPath(path, paint)
    return PointerIcon.create(bitmap, size/2f, size/2f)
  }
  override fun onResolvePointerIcon(event: MotionEvent, pointerIndex: Int): PointerIcon? {
    if (generation!=0L && event.getToolType(pointerIndex)==MotionEvent.TOOL_TYPE_MOUSE) {
      pointerIcon?.let { return it }
      val d=resources.displayMetrics.density
      val code=hoverCursor(token,generation,event.getX(pointerIndex)/d,event.getY(pointerIndex)/d)
      if (code in 5..12) return turnCursors.getOrPut(code) { turnCursor(code) }
      val axis=when (code) {
        1 -> PointerIcon.TYPE_HORIZONTAL_DOUBLE_ARROW
        2 -> PointerIcon.TYPE_TOP_LEFT_DIAGONAL_DOUBLE_ARROW
        3 -> PointerIcon.TYPE_VERTICAL_DOUBLE_ARROW
        4 -> PointerIcon.TYPE_TOP_RIGHT_DIAGONAL_DOUBLE_ARROW
        else -> null
      }
      if (axis!=null) return PointerIcon.getSystemIcon(context,axis)
    }
    return super.onResolvePointerIcon(event,pointerIndex)
  }
  override fun dispatchHoverEvent(event: MotionEvent): Boolean {
    if (generation!=0L && event.actionMasked==MotionEvent.ACTION_HOVER_EXIT)
      hoverCursor(token,generation,-1f,-1f)
    return super.dispatchHoverEvent(event)
  }
  override fun onInterceptTouchEvent(event: MotionEvent)=true
  override fun onTouchEvent(e: MotionEvent): Boolean {
    if(generation==0L)return false
    parent.requestDisallowInterceptTouchEvent(true)
    val action=e.actionMasked
    if(action !in listOf(MotionEvent.ACTION_DOWN,MotionEvent.ACTION_POINTER_DOWN,MotionEvent.ACTION_MOVE,MotionEvent.ACTION_UP,MotionEvent.ACTION_POINTER_UP,MotionEvent.ACTION_CANCEL))return false
    val indices=if(action==MotionEvent.ACTION_MOVE||action==MotionEvent.ACTION_CANCEL)(0 until e.pointerCount).toList() else listOf(e.actionIndex)
    val phase=when(action){MotionEvent.ACTION_DOWN,MotionEvent.ACTION_POINTER_DOWN->0;MotionEvent.ACTION_UP,MotionEvent.ACTION_POINTER_UP->2;MotionEvent.ACTION_CANCEL->3;else->1}
    val d=resources.displayMetrics.density
    val ink = inkSession?.takeIf { it.tracks(e, phase) }
    for(i in indices){
      val history=if(phase==1)e.historySize else 0
      val times=LongArray(history+1)
      val points=FloatArray((history+1)*5)
      val device=e.device
      val measured=e.getToolType(i)==MotionEvent.TOOL_TYPE_FINGER && device != null &&
        device.getMotionRange(MotionEvent.AXIS_TOUCH_MAJOR,e.source)!=null &&
        device.getMotionRange(MotionEvent.AXIS_TOUCH_MINOR,e.source)!=null
      for(h in 0..history){val past=h<history;times[h]=(if(past)e.getHistoricalEventTime(h) else e.eventTime)*1000000
        points[h*5]=(if(past)e.getHistoricalX(i,h) else e.getX(i))/d;points[h*5+1]=(if(past)e.getHistoricalY(i,h) else e.getY(i))/d;points[h*5+2]=if(past)e.getHistoricalPressure(i,h) else e.getPressure(i)
        if(measured){
          val major=if(past)e.getHistoricalTouchMajor(i,h) else e.getTouchMajor(i)
          val minor=if(past)e.getHistoricalTouchMinor(i,h) else e.getTouchMinor(i)
          val angle=if(past)e.getHistoricalOrientation(i,h) else e.getOrientation(i)
          if(major.isFinite()&&minor.isFinite()&&angle.isFinite()&&major>0&&minor>0){
            val x=sin(angle);val y=cos(angle)
            val width=sqrt(major*major*x*x+minor*minor*y*y)/d
            val height=sqrt(major*major*y*y+minor*minor*x*x)/d
            if(width.isFinite()&&height.isFinite()){points[h*5+3]=width;points[h*5+4]=height}
          }
        }
      }
      val pen=e.getToolType(i)==MotionEvent.TOOL_TYPE_STYLUS||e.getToolType(i)==MotionEvent.TOOL_TYPE_ERASER
      // MotionEvent ids are zero-based; shared Runtime reserves zero as invalid.
      // Widen before adding so each Android contact retains a unique identity.
      val pointer=e.getPointerId(i).toLong()+1L
      val tool = if (pen) 2 else 1
      if (ink == null) input(token,generation,pointer,times,points,phase,tool,pen)
      else {
        val accepted = inkInput(token, generation, pointer, times, points, phase, tool, pen,
          ink.needsStyle(), inkFeedback, inkStyle)
        ink.observe(e, phase, accepted, inkFeedback, inkStyle, d)
      }
    }
    return true
  }
}
