# React Native Demo 诊断

使用随 RN SDK 一起提供的 Demo。画板菜单中的「诊断」读取 Runtime 中生效的缓存预算。低、中、高、不限档位与 Web 共用契约。应用档位会从当前画板的诊断快照重开会话。

iOS Demo 通过 `demos/react-native/hosts/ios/AxiomDemoFiles.mm` 提供文件选择、分享、字体查找和快照压缩。构建 iOS Demo 宿主时把该文件加入应用 target，并链接系统 zlib。其他宿主可通过 `DemoFileHost` 提供自己的文件适配器。
