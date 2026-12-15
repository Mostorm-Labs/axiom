# Android RN Demo 的 S65 跟笔预览

Android 使用共享的 `@mostorm/axiom-react-native/demo` 入口。标准构建沿用现有
`App.tsx`、签名配置和应用 ID `com.axiomsdkconsumer`。朗国预览由
Android SDK 适配器提供。S65 和普通 arm64 Android 设备可安装同一 APK。

在 S65 打开「参数 → 笔迹加速」。Android RN Demo 默认开启朗国笔迹加速，选择「局部直刷」
和「仅圆头笔」，圆头笔的粗细变化为 0，圆头笔 Skia 预览默认开启。手动关闭后，加速层实际接手前仍由 Skia 预览。
也可以选择「全部书写笔刷（实验）」，设置从下一笔生效。加速层默认跟随当前笔刷的颜色、
有效不透明度和画面线宽。对照三层画面时，可把加速层设为 `#0866FF`、不透明度
`0.48`，并调整落笔显示延时、抬笔后隐藏时机和隐藏前停留。

## 两种刷新策略

Android SDK 只在启用加速的 64 位 S65 上尝试加载固件库，当前适配版本为
`AML311D2 1.0.0_1.0.2`。在「刷新策略」中切换。普通设备或驱动不可用时，
Skia 和 EGL 继续处理输入和绘制。

- **画板内刷新**（`surface`）通过 `refreshSurface` 提交到画板的纹理窗口。
  首批笔点可立即调度，后续按约 16 毫秒的间隔合并提交。没有新笔点时不重复刷新。
  默认等正式画面提交到 EGL 后再经过两个帧时机，最后收起朗国预览。可选「抬笔后」做对照。
- **局部直刷**（SDK 和 Demo 默认，实验，`region`）仅在无旋转的 3840 × 2160 主屏工作。
  每笔通过 `startAccelerateDraw` 接管显示，工作线程收到笔点后用 `refreshAccelerateDraw`
  提交变化区域，无需等待上述 16 毫秒间隔。
  抬笔就请求释放。隐藏时机和停留时间在切回画板内刷新时恢复。取消、失焦、多点接触、
  切换策略、关闭预览或切后台也会结束直刷。无新采样 800 毫秒或单笔占用达到 8 秒时，
  工作线程请求释放，当前笔迹仍由 Axiom 继续处理。

直刷涉及整块屏幕，固件故障可能需要重启大屏。仅在保存好工作后的专用设备上手动测试。
先验证画板内刷新能书写、切后台、返回、继续书写，再用相同笔刷和颜色对照直刷。
用真笔和高帧率录像核对跟手效果，系统截屏可能无法捕获显示层。应用显示「已就绪」
只表示适配器已准备好。每笔检查驱动的 `lock fb` 和 `unlock fb` 是否成对出现，
并实测菜单、系统画面和触控是否恢复。工作线程无法中断阻塞中的固件调用。

该固件要求在 `stopAccelerateDraw()` 前后调用 `refreshSurface(null, bitmap)`。
前一次用于结束绘制状态，否则驱动可能拒绝解锁。返回 false 时只重试一次，
持续失败会停用该进程的直刷。连续书写复用初始化结果，关闭预览后延迟清理空闲驱动。
切后台时延后移除纹理视图，避免在 Android 分发可见性变化时修改子视图列表。
可先用模拟驱动验证调用顺序和失败处理，全程不接管实屏。

```bash
mkdir -p out/s65/checks
javac -d out/s65/checks \
  sdk/android/src/main/java/dev/mostorm/axiom/xbh/InkRegionDriver.java \
  verification/sdk_rn_xbh_demo/InkRegionDriverTest.java
java -cp out/s65/checks dev.mostorm.axiom.xbh.InkRegionDriverTest
```

## 笔刷适用性

厂商 API 提交已经绘制好的 RGBA 位图。实验模式给钢笔、马克笔、粉笔、水彩等
持久笔刷使用简化圆头线条。Skia 实时预览和正式笔迹继续计算原有的压力、起收笔和
材质。激光笔与橡皮沿原有工具流程处理。

## 本机构建

使用仓库内的 [Android RN 宿主](../../demos/react-native/README.md#running-the-android-demo)。普通设备和 S65 共用同一个 APK。默认配置不需要系统签名。以下命令从当前工作树准备两个 SDK 包及 RN 依赖。

```sh
python3.12 tools/release/build_native_sdk.py --target android-arm64-v8a \
  --ndk "$ANDROID_HOME/ndk/27.2.12479018" \
  --build out/xbh-acceleration/native-build \
  --output out/xbh-acceleration/android-arm64-v8a

python3.12 demos/react-native/prepare.py android \
  --native-install out/xbh-acceleration/android-arm64-v8a
cd demos/react-native/hosts/android/android
./gradlew :app:assembleRelease :app:assembleReleaseAndroidTest
```

通过 `adb -s <设备序列号> install -r` 更新同签名的现有 Demo。在 S65 上分别用圆头笔
和钢笔测试两种适用范围，再写短笔和连续快速笔画，检查交接、撤销、重做、切后台及
菜单响应。普通 Android 用[输入回归](../sdk_controller/android/README.md)验证设置和
EGL 回退，真机画面的交接时序以 S65 测试为准。

## S65 系统签名对照包

若需对照系统签名，准备上述标准宿主后，在仓库根目录使用独立输出目录。验证脚本默认读取同一个安卓工程。`--consumer` 仍可指向其他兼容宿主。

```sh
python3.12 verification/sdk_rn_xbh_demo/prepare.py \
  --native-install out/xbh-acceleration/android-arm64-v8a \
  --output out/xbh-acceleration/rn-s65 --product S65 --system-uid
(cd out/xbh-acceleration/rn-s65/android && ./gradlew :app:assembleRelease)
```

此包的应用 ID 为 `com.mostorm.axiom.xbhpreview`，可与标准 Demo 并排安装。同一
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
