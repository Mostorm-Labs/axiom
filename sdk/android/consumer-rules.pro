# The S65 firmware resolves these native methods by their exact Java names.
-keep class com.xbh.whiteboard.AccelerateDraw { *; }
# Both entry points use name-based JNI binding, including in minified hosts.
-keepclasseswithmembernames class dev.mostorm.axiom.AxiomAndroidBridge { native <methods>; }
-keepclasseswithmembernames class dev.mostorm.axiom.AxiomCanvasView { native <methods>; }
# Constructed by JNI through its stable name and constructor.
-keep class dev.mostorm.axiom.AxiomBinaryResponse { public <init>(java.lang.String,byte[]); }
