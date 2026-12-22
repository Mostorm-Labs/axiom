#include <DefaultComponentsRegistry.h>
#include <DefaultTurboModuleManagerDelegate.h>
#include <FBReactNativeSpec.h>
#include <AxiomNativeSpec.h>
#include <react/renderer/components/AxiomNativeSpec/ComponentDescriptors.h>
#include <fbjni/fbjni.h>
namespace facebook::react {
std::shared_ptr<TurboModule> probeJavaProvider(const std::string& name,const JavaTurboModule::InitParams& params) {
 auto core=FBReactNativeSpec_ModuleProvider(name,params); return core ? core : AxiomNativeSpec_ModuleProvider(name,params);
}
void probeComponents(std::shared_ptr<const ComponentDescriptorProviderRegistry> registry) {
 AxiomNativeSpec_registerComponentDescriptorsFromCodegen(registry);
}
}
JNIEXPORT jint JNICALL JNI_OnLoad(JavaVM* vm,void*) {
 return facebook::jni::initialize(vm,[]{
  facebook::react::DefaultTurboModuleManagerDelegate::javaModuleProvider=&facebook::react::probeJavaProvider;
  facebook::react::DefaultComponentsRegistry::registerComponentDescriptorsFromEntryPoint=&facebook::react::probeComponents;
 });
}
