cmake_minimum_required(VERSION 3.22)
project(AxiomAndroid LANGUAGES CXX)
if(NOT AXIOM_NATIVE_SDK_ROOT)
 message(FATAL_ERROR "AXIOM_NATIVE_SDK_ROOT must point to the matching Android native SDK")
endif()
add_library(axiom_runtime SHARED IMPORTED)
set_target_properties(axiom_runtime PROPERTIES IMPORTED_LOCATION "${AXIOM_NATIVE_SDK_ROOT}/lib/${ANDROID_ABI}/libaxiom.so" INTERFACE_INCLUDE_DIRECTORIES "${AXIOM_NATIVE_SDK_ROOT}/include")
add_library(axiom_android_jni SHARED src/main/cpp/axiom_jni.cpp)
target_compile_features(axiom_android_jni PRIVATE cxx_std_20)
target_link_libraries(axiom_android_jni PRIVATE axiom_runtime android log)
# This shared JNI bridge is packaged separately from libaxiom.so, in both
# the standalone AAR and React Native. Match the runtime's ELF page alignment.
target_link_options(axiom_android_jni PRIVATE "-Wl,-z,max-page-size=16384" "-Wl,-z,common-page-size=16384")
