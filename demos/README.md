# Axiom Demo

`shared/` 保存 Web 与 RN 共用的控件、绘图预设和诊断文件格式，`assets/` 保存应用图标。SDK 的控制器、平台适配器和 Runtime 继续拥有画板行为。Demo 使用公开接口管理应用菜单、文件和画板切换。

| 入口 | 源码 | 使用方式 |
| --- | --- | --- |
| Web | [example.html](web/example.html) | 解压同版本的 `axiom-demo-web.zip`，或按下方命令组装 |
| RN、RNW、RN Web | [example.tsx](react-native/example.tsx) | [各端宿主说明](react-native/README.md) |
| Windows C++ | [main.cpp](windows-cpp/main.cpp) | 解压 `axiom-demo-windows.zip` 运行 `axiom_example.exe`。用 [SDK 说明](../sdk/windows/README.md) 编译包内的 `example/` |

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
- RN 的公共包保留 `@mostorm/axiom-react-native/demo` 和现有根导出，组装时从这里复制一次界面源码。四个平台依赖公共包，宿主工程独立维护。Android 的标准与 S65 调试包复用同一组装函数。
- Windows C++ Demo 和外部 DLL 验证使用同一份示例源码。C 加载器和桥接测试只在 `verification/sdk_windows_dll` 中构建。独立的 [WPF 批注调试应用](../apps/windows_annotation/README.md) 也可随 RNW Demo 一起构建。
