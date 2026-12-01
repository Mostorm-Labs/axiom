# Android RN Demo 的 S65 跟笔预览

Android 使用共享的 `@mostorm/axiom-react-native/demo` 入口。宿主代码放在
`sdk/react-native/demo/android/java`。标准构建沿用现有 `App.tsx`、签名配置
和应用 ID `com.axiomsdkconsumer`。Pixel 等设备使用同一个 APK。

在 S65 上选中圆头笔，打开「参数 → 朗国跟笔预览」。选项默认关闭。当前适配的
固件库版本为 `AML311D2 1.0.0_1.0.2`。从落笔到抬笔，模块使用原始笔事件和
批量移动采样绘制半透明蓝线。蓝线宽度约为设置笔宽的三分之二，不透明度为 48%。
移动采样有界，位图提交间隔至少约 16 毫秒。抬笔、取消、多点接触、切后台或
窗口失焦时隐藏蓝线。共享 Runtime 的琥珀黄预览不透明度为 55%，已提交笔迹
以笔刷原色展示，仍可正常撤销和重做。

S65 固件的 `startAccelerateDraw` 会暂停整屏合成。Demo 只使用厂商的
`refreshSurface`，将像素提交到自己的纹理窗口。对实际笔到屏延迟的评估使用
真笔和高帧率录像进行开关对照。

## 笔刷适用性

厂商 API 提交已经绘制好的 RGBA 位图。当前圆头预览使用固定笔宽和圆端点，
Runtime 继续计算正式笔迹的压力、平滑与起收笔。马克笔适合用有角度的扁头轮廓
制作轻量预览。粉笔颗粒、蜡笔纸纹与沉积、水彩湿边需要 Runtime 的材质计算。
激光笔的轨迹按时间衰减，仍由 Runtime 驱动。纹理笔刷使用同一位图接口可以显示
已算好的像素，净收益取决于生成与复制成本。

## 本机构建

使用已有的 Android RN 消费者工程和与之匹配的预编译 Axiom 运行时。以下示例
使用本机的 `out/rn-consumer`。准备脚本注册可选模块并声明固件库，保留现有
应用入口。APK 内置 JavaScript。

```sh
python3 verification/sdk_rn_xbh_demo/prepare.py \
  --consumer out/rn-consumer \
  --output out/xbh-acceleration/rn-demo \
  --product S65

cd out/xbh-acceleration/rn-demo/android
./gradlew --offline -PreactNativeArchitectures=arm64-v8a :app:assembleRelease
```

通过 `adb install -r` 更新同签名的现有 Demo。验证打开参数、画板菜单、写一笔、
连续写两笔、撤销与重做，再在长笔画中切到桌面并返回。在 Pixel 验证普通绘制和
菜单。用 `adb logcat -s AxiomXbhPreview` 核对 S65 的画板内预览提交。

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
