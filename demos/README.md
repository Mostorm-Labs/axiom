# Axiom Demo

`shared/` 保存 Web 与 RN 共用的控件、绘图预设和诊断文件格式，`assets/` 保存应用图标。SDK 的控制器、平台适配器和 Runtime 继续拥有画板行为。Demo 使用公开接口管理应用菜单、文件和画板切换。

| 入口 | 源码 | 使用方式 |
| --- | --- | --- |
| Web | [example.html](web/example.html) | 解压同版本的 `axiom-demo-web.zip`，或按下方命令组装 |
| RN Android（普通设备和 S65） | [Android 工程](react-native/hosts/android/android/settings.gradle) | [构建 APK](react-native/README.md#running-the-android-demo) |
| RN iPhone、iPad | [iOS 工程](react-native/hosts/ios/ios/AxiomSdkConsumer.xcodeproj/project.pbxproj) | [运行 iOS Demo](react-native/README.md#running-the-ipad-demo) |
| RN macOS | [macOS 工程](react-native/hosts/macos/macos/AxiomSdkConsumer.xcodeproj/project.pbxproj) | [运行 macOS Demo](react-native/README.md#running-the-macos-demo) |
| RN Windows | [RNW 解决方案](react-native/hosts/windows/windows/AxiomRNPhysical.sln) | [构建 RNW Demo](react-native/README.md#running-the-windows-demo) |
| RN Web | [浏览器入口](react-native/hosts/web/main.tsx) | [运行 RN Web](react-native/README.md#running-the-react-native-web-demo) |
| Windows C++ | [main.cpp](windows-cpp/main.cpp) | 解压 `axiom-demo-windows.zip` 运行 `axiom_example.exe`。用 [SDK 说明](../sdk/windows/README.md) 编译包内的 `example/` |

## Web 与 React Native 画板背景

在「… → 背景」选择底色，预览线会显示默认墨色。点击「应用背景」后，按可见底色的加权明度（0.2126 R + 0.7152 G + 0.0722 B）切换主题。明度不超过 50% 时使用深色界面和白色首格，超过时使用浅色界面和黑色首格。图案颜色不参与判断。颜色选择器使用屏幕显示值，SDK 在目标视图模式下接收逆变换后的文档颜色。

「… → 设置 → 外观」的日月开关使用 SDK 的本地视图变换。若反转 HSL 明度后仍未跨过明暗分界（例如纯蓝、纯黄），Demo 会通过背景编辑将底色向目标黑色或白色混合 60%，再切一次恢复原底色。此时背景编辑会进入文档历史。

两端共用 `demos/shared/demo-controls.mjs` 的配色逻辑。每张画板独立记录底色对应的显示模式，撤销、重做或切换画板时一同恢复。

## Web 与 React Native 笔盘

Web Demo 默认打开 [底部一体版](web/example.html)，一级工具和画笔放在底部同一条工具栏里。两版共用本地画笔顺序。

便签、图形常驻工具栏。点击加号，按钮变成叉号，菜单从底部向上依次为 Insert、Text、Section、Table、Comment。Insert 进入文件选项。点击叉号、点外部或按 Esc 可关闭菜单，文件页按 Esc 返回上一级。桌面主工具的选中态为 46 px 品牌蓝实底和白色图标。窄屏选中对象后，编辑当前选区的入口位于画板菜单。

[上下分置版](web/example.html?layout=split) 保留作对比，使用 `example.html?layout=split` 打开。此版初始进入点选模式，点击顶部「画笔」展开底部笔盘，顶部图标随选中的画笔或橡皮擦变化。再次点击收起笔盘，保留当前工具和图标。切换其他工具时自动收起。窄屏下一级工具排在标题下方。

工具条前两项依次为平移和点选。撤销和重做位于左下角，与地图和缩放共用一条工具栏。收起笔盘后仍可使用，右侧翻页栏与它沿底边对齐。笔盘显示四支半，默认第五位是橡皮擦。轻点选中，再点一次打开设置。每支笔的五档笔宽与颜色同窗调节，放下后仍显示自己的墨色。单行色板提供黑、蓝、绿、黄、红和自定义色盘。首格在亮色主题下为黑色，在暗色主题下为白色。所有预设与自定义墨色都按画板的 HSL 明度反转规则显示，原始颜色保持不变。橡皮擦可调擦除方式和局部擦除直径。直接横滑浏览，按住约 360 毫秒再拖动调整顺序。拖至笔架两端可移动到屏外位置，松开确定。笔盘顺序跟随本地偏好，不改变文档历史、画笔参数或 SDK 的预设编号。

在支持键盘的 Web 页面中，按 Esc 取消拖动，按 Alt 加左右方向键移动焦点所在的画笔。修改 [Web 画具路径](web/pen-rack.mjs) 或 [材质颜色](web/pen-rack.css) 后，从仓库根目录执行 `node verification/sdk_js/generate_pen_art.mjs`，为 RN 重新生成带有可着色图层的画具资源。验证环境使用仓库的 Playwright 依赖，可通过 `CHROME_EXECUTABLE` 指定浏览器。

在包含 `example.html` 和 `rn-web.html` 的同一个 Demo 服务上，执行 `node verification/sdk_js/verify_pen_rack.mjs <Demo服务地址>` 验证两套界面的鼠标和触屏排序。执行 `node verification/sdk_js/verify_eraser_controls.mjs <Demo服务地址>` 验证擦除和撤销。

## 统一管理 RN 宿主

五端共用 [example.tsx](react-native/example.tsx)。每端的工程、依赖锁文件、入口和平台专属代码都在 [hosts](react-native/hosts) 下。原生端通过公共包的 `/demo` 入口加载 UI。Web 端通过同一份源码调用 WASM SDK。新增控件和交互先改共享 UI，设备加速留在 SDK 适配层。

在仓库根目录运行以下命令之一。原生端默认按 [SDK 版本](../sdk/version.json) 从已配置的 `@mostorm` npm 源读取公共包及对应平台包。也可以使用[同次构建的本地 SDK](react-native/README.md#preparing-a-host)，在发布前测试本工作树的改动。无需复制其他工作树的工程。

```sh
python3.12 demos/react-native/prepare.py android
python3.12 demos/react-native/prepare.py ios
python3.12 demos/react-native/prepare.py macos
python3.12 demos/react-native/prepare.py windows
python3.12 demos/react-native/prepare.py web
```

签名、私钥、`vendor/`、`node_modules/`、Pods 和本地构建产物留在本机。仓库保留 Gradle Wrapper 和 Xcode 共享 Scheme。Android 同一 APK 在普通设备使用 EGL，在支持的 S65 上自动尝试朗国加速。

## 本地组装 Web Demo

在仓库根目录执行。把 `AXIOM_WEB_SDK_DIR` 指向一个完整的已安装 JS SDK 目录，使用同一构建的 JS、类型、WASM 和 worker。输出目录应为空或尚未创建。

```sh
export AXIOM_WEB_DEMO_DIR="$PWD/out/demo-web"
python3 tools/release/demo_package.py --web-sdk "$AXIOM_WEB_SDK_DIR" --output "$AXIOM_WEB_DEMO_DIR"
python3 demos/web/serve.py --directory "$AXIOM_WEB_DEMO_DIR" --host 0.0.0.0 --port 4186 \
  --tls-cert "$AXIOM_DEMO_TLS_CERT" --tls-key "$AXIOM_DEMO_TLS_KEY"
```

用证书覆盖的局域网主机名或地址访问 `https://<host>:4186/example.html`。私钥放在服务目录外。部署时只需生成的目录。页面、字体、授权文件、图标和服务器均随 Demo 提供。

## 打包和验证

- Web SDK ZIP 和 npm 包只含库及其配套文件。Demo 组装和浏览器验证使用同一个文件清单。发布校验会逐项比对 Demo 和 SDK 的文件哈希。
- RN 的公共包保留 `@mostorm/axiom-react-native/demo` 和现有根导出，组装时从这里复制一次界面源码。四个原生宿主分别安装公共包和对应平台包。Android 的标准与 S65 调试包复用同一组装函数。
- Windows C++ Demo 和外部 DLL 验证使用同一份示例源码。C 加载器和桥接测试只在 `verification/sdk_windows_dll` 中构建。独立的 [WPF 批注调试应用](../apps/windows_annotation/README.md) 也可随 RNW Demo 一起构建。
