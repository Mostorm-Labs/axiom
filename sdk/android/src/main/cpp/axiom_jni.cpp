#include <jni.h>
#include <android/native_window_jni.h>
#include <axiom/native.h>
#include <array>
#include <limits>
#include <stdexcept>
#include <string>
#include <vector>
namespace {
// JNI's GetStringUTFChars/NewStringUTF use modified UTF-8, which corrupts
// supplementary Unicode in JSON. Use Java's standard UTF-8 codec at this seam.
std::string string(JNIEnv* env,jstring text){
 if(!text)throw std::invalid_argument("string");
 const auto type=env->FindClass("java/lang/String");
 const auto method=env->GetMethodID(type,"getBytes","(Ljava/lang/String;)[B");
 const auto encoding=env->NewStringUTF("UTF-8");
 auto data=static_cast<jbyteArray>(env->CallObjectMethod(text,method,encoding));
 env->DeleteLocalRef(encoding);env->DeleteLocalRef(type);
 if(env->ExceptionCheck()||!data)throw std::runtime_error("UTF-8 encoding");
 const auto n=env->GetArrayLength(data);std::string result(n,'\0');
 env->GetByteArrayRegion(data,0,n,reinterpret_cast<jbyte*>(result.data()));env->DeleteLocalRef(data);return result;
}
jstring string(JNIEnv* env,const std::string& text){
 const auto type=env->FindClass("java/lang/String");
 const auto constructor=env->GetMethodID(type,"<init>","([BLjava/lang/String;)V");
 const auto encoding=env->NewStringUTF("UTF-8");const auto data=env->NewByteArray(static_cast<jsize>(text.size()));
 if(!data)throw std::runtime_error("UTF-8 buffer");
 env->SetByteArrayRegion(data,0,static_cast<jsize>(text.size()),reinterpret_cast<const jbyte*>(text.data()));
 auto result=static_cast<jstring>(env->NewObject(type,constructor,data,encoding));
 env->DeleteLocalRef(data);env->DeleteLocalRef(encoding);env->DeleteLocalRef(type);return result;
}
std::vector<std::uint8_t> bytes(JNIEnv* env,jbyteArray value){const auto count=env->GetArrayLength(value);if(count>134217728)throw std::invalid_argument("bytes");std::vector<std::uint8_t> data(count);env->GetByteArrayRegion(value,0,count,reinterpret_cast<jbyte*>(data.data()));return data;}
void failure(JNIEnv* env,const std::exception& e){env->ThrowNew(env->FindClass("java/lang/IllegalStateException"),e.what());}
std::vector<axiom_native_sample_v2> pointerSamples(JNIEnv* env, jlong pointer, jlongArray time,
                                                  jfloatArray points, jint phase, jint tool, jboolean pressure) {
 const auto count=env->GetArrayLength(time);
 if(count<1||count>4096||env->GetArrayLength(points)!=count*5)return {};
 std::vector<jlong> times(count);std::vector<float> values(count*5);
 env->GetLongArrayRegion(time,0,count,times.data());
 env->GetFloatArrayRegion(points,0,count*5,values.data());
 if(env->ExceptionCheck())return {};
 std::vector<axiom_native_sample_v2> samples;samples.reserve(count);
 for(jsize i=0;i<count;++i){
  const auto offset=i*5;
  axiom_native_sample sample{2,std::uint64_t(pointer),std::uint64_t(times[i]),values[offset],values[offset+1],values[offset+2],
                             0,0,std::uint32_t(phase),std::uint32_t(tool),std::uint32_t(pressure?1:0),0};
  const bool geometry=values[offset+3]>0&&values[offset+4]>0;
  samples.push_back({sizeof(axiom_native_sample_v2),1,sample,values[offset+3],values[offset+4],geometry?1U:0U});
 }
 return samples;
}
}
extern "C" {
JNIEXPORT jint JNICALL Java_dev_mostorm_axiom_AxiomAndroidBridge_initializeRuntime(JNIEnv*,jobject){return axiom_native_initialize(nullptr,0);}
JNIEXPORT jstring JNICALL Java_dev_mostorm_axiom_AxiomAndroidBridge_create(JNIEnv* e,jobject,jstring options,jbyteArray snapshot){try{const auto json=string(e,options);const auto data=bytes(e,snapshot);char token[33]{};if(axiom_native_create(json.data(),json.size(),data.data(),data.size(),token))throw std::runtime_error("create rejected");return e->NewStringUTF(token);}catch(const std::exception& ex){failure(e,ex);return nullptr;}}
JNIEXPORT jstring JNICALL Java_dev_mostorm_axiom_AxiomAndroidBridge_call(JNIEnv* e,jobject,jstring token,jstring request,jbyteArray input){try{const auto s=string(e,token),json=string(e,request);const auto data=bytes(e,input);axiom_native_buffer buffer=0;if(axiom_native_call(s.c_str(),json.data(),json.size(),data.data(),data.size(),&buffer))throw std::runtime_error("call rejected");struct Release{axiom_native_buffer b;~Release(){axiom_native_buffer_release(b);}}release{buffer};size_t n=0;axiom_native_buffer_copy(buffer,nullptr,0,&n);std::string reply(n,'\0');if(axiom_native_buffer_copy(buffer,reply.data(),reply.size(),&n))throw std::runtime_error("buffer copy");return string(e,reply);}catch(const std::exception& ex){failure(e,ex);return nullptr;}}
JNIEXPORT jobject JNICALL Java_dev_mostorm_axiom_AxiomAndroidBridge_callBinary(JNIEnv* e,jobject,jstring token,jstring request,jbyteArray input){try{
 const auto s=string(e,token),json=string(e,request);const auto data=bytes(e,input);
 axiom_native_buffer response=0,payload=0;
 if(axiom_native_call_binary(s.c_str(),json.data(),json.size(),data.data(),data.size(),&response,&payload))throw std::runtime_error("call rejected");
 struct Release{axiom_native_buffer a,b;~Release(){if(a)axiom_native_buffer_release(a);if(b)axiom_native_buffer_release(b);}}release{response,payload};
 size_t n=0;if(axiom_native_buffer_copy(response,nullptr,0,&n)!=AXIOM_NATIVE_BUFFER_TOO_SMALL)throw std::runtime_error("response size");
 std::string reply(n,'\0');if(axiom_native_buffer_copy(response,reply.data(),n,&n))throw std::runtime_error("response copy");
 size_t count=0;if(payload&&axiom_native_buffer_copy(payload,nullptr,0,&count)!=AXIOM_NATIVE_BUFFER_TOO_SMALL)throw std::runtime_error("payload size");
 if(count>static_cast<size_t>(std::numeric_limits<jsize>::max()))throw std::runtime_error("payload too large");
 auto resultBytes=e->NewByteArray(static_cast<jsize>(count));if(!resultBytes)throw std::runtime_error("payload allocation");
 if(payload){auto* destination=e->GetByteArrayElements(resultBytes,nullptr);if(!destination)throw std::runtime_error("payload access");
  const auto status=axiom_native_buffer_copy(payload,destination,count,&count);
  e->ReleaseByteArrayElements(resultBytes,destination,status?JNI_ABORT:0);
  if(status||e->ExceptionCheck())throw std::runtime_error("payload copy");}
 auto resultJson=string(e,reply);auto type=e->FindClass("dev/mostorm/axiom/AxiomBinaryResponse");
 if(!type||!resultJson||e->ExceptionCheck())throw std::runtime_error("response type");
 auto constructor=e->GetMethodID(type,"<init>","(Ljava/lang/String;[B)V");
 if(!constructor||e->ExceptionCheck())throw std::runtime_error("response constructor");
 auto result=e->NewObject(type,constructor,resultJson,resultBytes);
 e->DeleteLocalRef(type);e->DeleteLocalRef(resultJson);e->DeleteLocalRef(resultBytes);return result;
 }catch(const std::exception& ex){if(!e->ExceptionCheck())failure(e,ex);return nullptr;}}
JNIEXPORT jstring JNICALL Java_dev_mostorm_axiom_AxiomAndroidBridge_importLegacyJson(JNIEnv* e,jobject,jstring token,jint action,jbyteArray input,jstring font){try{const auto s=string(e,token),f=font?string(e,font):std::string{};const auto data=bytes(e,input);axiom_native_buffer buffer=0;if(axiom_native_import_legacy_json(s.c_str(),static_cast<std::uint32_t>(action),data.data(),data.size(),f.empty()?nullptr:f.data(),f.size(),&buffer))throw std::runtime_error("legacy import rejected");struct Release{axiom_native_buffer b;~Release(){axiom_native_buffer_release(b);}}release{buffer};size_t n=0;axiom_native_buffer_copy(buffer,nullptr,0,&n);std::string reply(n,'\0');if(axiom_native_buffer_copy(buffer,reply.data(),reply.size(),&n))throw std::runtime_error("buffer copy");return string(e,reply);}catch(const std::exception& ex){failure(e,ex);return nullptr;}}
JNIEXPORT jboolean JNICALL Java_dev_mostorm_axiom_AxiomAndroidBridge_dispose(JNIEnv* e,jobject,jstring token){try{return axiom_native_close(string(e,token).c_str())==0;}catch(const std::exception& ex){failure(e,ex);return false;}}
JNIEXPORT jlong JNICALL Java_dev_mostorm_axiom_AxiomCanvasView_attach(JNIEnv* e,jobject,jstring token,jobject a,jobject b,jfloat w,jfloat h,jfloat d){try{const auto s=string(e,token);auto* first=ANativeWindow_fromSurface(e,a);auto* second=ANativeWindow_fromSurface(e,b);axiom_native_view view{sizeof(view),1,first,second,w,h,d};std::uint64_t generation=0;const auto code=axiom_native_attach(s.c_str(),&view,&generation);ANativeWindow_release(first);ANativeWindow_release(second);return code?0:static_cast<jlong>(generation);}catch(const std::exception& ex){failure(e,ex);return 0;}}
JNIEXPORT jboolean JNICALL Java_dev_mostorm_axiom_AxiomCanvasView_detach(JNIEnv* e,jobject,jstring t,jlong g){return axiom_native_detach(string(e,t).c_str(),std::uint64_t(g))==0;}
JNIEXPORT jboolean JNICALL Java_dev_mostorm_axiom_AxiomCanvasView_resize(JNIEnv* e,jobject,jstring t,jlong g,jfloat w,jfloat h,jfloat d){return axiom_native_resize(string(e,t).c_str(),std::uint64_t(g),w,h,d)==0;}
JNIEXPORT jboolean JNICALL Java_dev_mostorm_axiom_AxiomCanvasView_frame(JNIEnv* e,jobject,jstring t,jlong g){return axiom_native_frame(string(e,t).c_str(),std::uint64_t(g))==0;}
JNIEXPORT jint JNICALL Java_dev_mostorm_axiom_AxiomCanvasView_hoverCursor(
    JNIEnv* e, jobject, jstring token, jlong generation, jfloat x, jfloat y) {
  uint32_t cursor=0;
  return axiom_native_hover_cursor(string(e,token).c_str(),std::uint64_t(generation),x,y,&cursor)==AXIOM_NATIVE_OK
    ? static_cast<jint>(cursor) : 0;
}
JNIEXPORT jboolean JNICALL Java_dev_mostorm_axiom_AxiomCanvasView_input(
    JNIEnv* e,jobject,jstring t,jlong g,jlong pointer,jlongArray time,jfloatArray points,
    jint phase,jint tool,jboolean pressure) {
 try {
  const auto samples=pointerSamples(e,pointer,time,points,phase,tool,pressure);
  return !samples.empty()&&axiom_native_input_v2(string(e,t).c_str(),std::uint64_t(g),samples.data(),samples.size())==0;
 }catch(const std::exception& ex){failure(e,ex);return false;}
}
JNIEXPORT jlong JNICALL Java_dev_mostorm_axiom_AxiomCanvasView_inkFrame(JNIEnv* e,jobject,jstring t,jlong g,jlong covered) {
 try {
  std::uint64_t presented=0;
  const auto session=string(e,t);
  const auto status=covered>0
      ? axiom_native_android_ink_covered_frame(session.c_str(),std::uint64_t(g),2,std::uint64_t(covered),&presented)
      : axiom_native_android_ink_frame(session.c_str(),std::uint64_t(g),&presented);
  return status==AXIOM_NATIVE_OK ? static_cast<jlong>(presented) : 0;
 }catch(const std::exception& ex){failure(e,ex);return 0;}
}
JNIEXPORT jboolean JNICALL Java_dev_mostorm_axiom_AxiomCanvasView_inkInput(
    JNIEnv* e,jobject,jstring t,jlong g,jlong pointer,jlongArray time,jfloatArray points,
    jint phase,jint tool,jboolean pressure,jboolean readStyle,jlongArray feedback,jfloatArray style) {
 try {
  if(e->GetArrayLength(feedback)!=3||e->GetArrayLength(style)!=5)return false;
  const auto samples=pointerSamples(e,pointer,time,points,phase,tool,pressure);
  axiom_android_ink_feedback ink{};
  ink.size=sizeof(ink);ink.abi_version=AXIOM_NATIVE_ABI_VERSION;
  if(samples.empty() || axiom_native_android_ink_input_v2(string(e,t).c_str(),std::uint64_t(g),
      samples.data(),samples.size(),readStyle?1:0,&ink)!=AXIOM_NATIVE_OK)return false;
  const std::array<jlong,3> facts{ink.admitted,ink.kind,static_cast<jlong>(ink.committed_generation)};
  e->SetLongArrayRegion(feedback,0,facts.size(),facts.data());
  if(readStyle) {
   const std::array<jfloat,5> paint{ink.width,ink.rgba[0],ink.rgba[1],ink.rgba[2],ink.rgba[3]};
   e->SetFloatArrayRegion(style,0,paint.size(),paint.data());
  }
  return !e->ExceptionCheck();
 }catch(const std::exception& ex){failure(e,ex);return false;}
}
}
