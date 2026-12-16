# Axiom 本地调试应用

| 目录 | 用途 | 接入方式 |
| --- | --- | --- |
| [windows_annotation](windows_annotation/README.md) | WPF 桌面批注，调试透明画布、手写预览、工具栏和导出 | 直接使用已安装的 Windows SDK，也可由 [RNW Demo](../demos/react-native/README.md#desktop-annotation-on-windows-11) 一起构建 |
| [brush_lab](brush_lab/CMakeLists.txt) | 画笔验证工具及测试 | 用 `AXIOM_BUILD_BRUSH_LAB=ON` 加入默认构建，或在渲染配置中按目标构建。画笔测试由 `BUILD_TESTING` 管理 |

批注调试应用在 Axiom 内独立维护。产品侧批注由产品仓库另行接入，两个仓库之间没有源码路径依赖。

Web、React Native、RNW 和 Windows C++ 示例见 [demos](../demos/README.md)。共享的 Windows 和 Web 平台适配代码位于 `runtime/platform`。

## 旧版验证入口

- `verification/minimal_runtime_host` 保留 Runtime 宿主回归。Windows 调试宿主可用 `AXIOM_BUILD_MINIMAL_RUNTIME_HOST=ON` 加入默认构建。
- `verification/legacy_canvas` 保留 G3 兼容测试。需要复现时启用 `AXIOM_BUILD_LEGACY_CANVAS_DEMO=ON` 和渲染配置。

常规 SDK 安装不包含这些验证宿主。
