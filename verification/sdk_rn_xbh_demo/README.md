# Android RN Demo 的 S65 跟笔预览

Android 使用共享的 `@mostorm/axiom-react-native/demo` 入口。标准构建沿用现有
`App.tsx`、签名配置和应用 ID `com.axiomsdkconsumer`。朗国预览由
Android SDK 适配器提供。S65 和普通 arm64 Android 设备可安装同一 APK。

在 S65 打开「参数 → 笔迹加速 → 朗国笔迹加速」。开关默认关闭。选择「仅圆头笔」
或「全部书写笔刷（实验）」，设置从下一笔生效。加速层默认跟随当前笔刷的颜色、
有效不透明度和画面线宽。对照三层画面时，可把加速层设为 `#0866FF`、不透明度
`0.48`，并调整落笔显示延时、抬笔后隐藏时机和隐藏前停留。

默认等这一笔的正式画面提交到 EGL 后再经过两个帧时机，最后收起朗国预览。
「抬笔后」可用于直接对照。每笔独立交接，可继续书写。取消、失焦、多点接触或
切后台清理临时笔迹。普通设备或驱动不可用时由 Skia 和 EGL 继续处理输入和绘制。

Android SDK 只在启用加速的 64 位 S65 上尝试加载固件库，当前适配版本为
`AML311D2 1.0.0_1.0.2`。`refreshSurface` 把像素提交到画板自己的纹理窗口，
因此可以继续使用画板菜单和系统 UI。用真笔和高帧率录像核对笔到屏延迟与交接。

## 笔刷适用性

厂商 API 提交已经绘制好的 RGBA 位图。实验模式给钢笔、马克笔、粉笔、水彩等
持久笔刷使用简化圆头线条。Skia 实时预览和正式笔迹继续计算原有的压力、起收笔和
材质。激光笔与橡皮沿原有工具流程处理。

## 本机构建

使用已安装 React Native 依赖的 `AxiomSdkConsumer` 工程。从当前 Axiom 工作树构建
Android SDK，再用同一工作树的适配器、公共 TS 和 Demo 打包 Release APK。

```sh
python3.12 tools/release/build_native_sdk.py --target android-arm64-v8a \
  --ndk "$ANDROID_HOME/ndk/27.2.12479018" \
  --build out/xbh-acceleration/native-build \
  --output out/xbh-acceleration/android-arm64-v8a

python3 verification/sdk_rn_xbh_demo/prepare.py \
  --consumer out/rn-consumer \
  --output out/xbh-acceleration/rn-demo \
  --native-install out/xbh-acceleration/android-arm64-v8a \
  --product S65

cd out/xbh-acceleration/rn-demo/android
./gradlew --offline -PreactNativeArchitectures=arm64-v8a :app:assembleRelease
```

通过 `adb -s <设备序列号> install -r` 更新同签名的现有 Demo。在 S65 上分别用圆头笔
和钢笔测试两种适用范围，再写短笔和连续快速笔画，检查交接、撤销、重做、切后台及
菜单响应。普通 Android 用[输入回归](../sdk_controller/android/README.md)验证设置和
EGL 回退，真机画面的交接时序以 S65 测试为准。

## S65 系统签名对照包

若需对照系统签名，使用新输出目录和 `--product S65 --system-uid`。此包的
应用 ID 为 `com.mostorm.axiom.xbhpreview`，可与标准 Demo 并排安装。同一
签名配置适用于整个 APK，私钥只在本机签名时读取。将密码设置到当前进程的
`AXIOM_XBH_STORE_PASSWORD` 和 `AXIOM_XBH_KEY_PASSWORD`。在仓库根目录执行
以下命令。[Android 应用签名](https://developer.android.com/studio/publish/app-signing)

```sh
python3 verification/sdk_rn_xbh_demo/sign_demo.py \
  --apksigner "$ANDROID_HOME/build-tools/36.0.0/apksigner" \
  --apk out/xbh-acceleration/rn-s65/android/app/build/outputs/apk/release/app-release.apk \
  --output out/xbh-acceleration/rn-s65/axiom-xbh-s65.apk \
  --keystore "$AXIOM_XBH_KEYSTORE" --alias "$AXIOM_XBH_KEY_ALIAS"
```
