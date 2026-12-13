# 笔迹加速验收记录

记录日期为 2026-12-13，时间按 Asia/Shanghai。版本范围与配置见[接口清单](README.md)。

## 已发布版本及历史实测

| 对象 | 依据 | 已观察到的结果 |
|---|---|---|
| 2.2.0.123 | [发布记录](https://github.com/Mostorm-Labs/axiom/releases/tag/v2.2.0) · [构建 123](https://github.com/Mostorm-Labs/axiom/actions/runs/49085652751) · 源码 `405199703` | 发布时核对了 9 个归档和 6 个 npm 包的发布回执。包含统一配置与 Windows 修复 |
| Windows 11 RNW 大屏 | [610b2c122](https://github.com/Mostorm-Labs/axiom/commit/610b2c122055ff4c7760c19e3a9dfc7b84dabc88) | 手指连续书写、折返及双指缩放，采样到 54 个对象，未观察到新的 Ink 合成错误。用户确认跟手正常。蓝色 0.48 为对照覆盖 |
| Windows 失效恢复 | 同一 Windows 修复批次 | 合成写入与临时笔尖到期并发复测 10 轮，每轮 128 次。模拟合成目标占用后，普通输入结束再接回预览，保留会话、视口和设置 |
| Windows 普通画板和批注 | 同一批次的 WPF 本地副本及批注工具 | 普通画板以最小配置验证预览、落笔、撤销和关闭。批注验证颜色、线宽、交接和橡皮 |
| Android 原生和 RN | [e854dfa19](https://github.com/Mostorm-Labs/axiom/commit/e854dfa19bdae56992efbdf040c512b5828c6c88) | S65 画板内刷新，原生 AAR 用模拟触笔测得 12、24 逻辑单位对应 38、72 物理像素，密度为 3。不透明度 0.25 和 0.75 对应 Alpha 64 和 191。禁用和马克笔无额外覆盖。RN 验证设备就绪和切换，普通 Android 验证回退 |

历史失败包括 Windows 并行编译期间两次像素断言失败和一次旧批注触摸计数失败，后续串行复测通过。不能据此排除偶发波动。实屏观察不等同于高速摄影所得的端到端 P95 延迟。上述版本均不含新增回调。

## 当前开发工作树

基线为 `68f22a0e21e76072026c14602a5f699b8c42e6bc`，本地构建标识为 `2.2.0.0`，包含未提交变更。以下检查只覆盖本次状态通知和接口变更。

| 检查 | 结果 |
|---|---|
| [离线接口目录](Axiom-SDK.html) | Chrome 检索、分层筛选和 CSV 导出通过。145 个共享方法的完整名称已与真实 RN 传输控制器逐项比对 |
| [RN 事件测试](../../../../../verification/sdk_controller/native_ink_events_test.mjs) | 通过。模拟平台和控制模块，调用真实控制器工厂。覆盖首次、相同状态去重、设置更新、短暂恢复、退订、延迟结果、监听器异常和笔盘显示条件 |
| RN Android 与 RNW | 按当前分包规则组装的 TypeScript 类型检查通过。Android ARM64 外部消费者构建和模拟器输入、EGL 回退测试通过。最初沿用旧单包模板时 Android 误收了 Windows 弹层描述，按正式公共包加平台包布局复测通过 |
| RN 笔盘 | 普通 Android 实际显示设备不支持的原因且无提示点。另用独立测试宿主注入就绪和回退事件，确认选中笔的右上角绿点转琥珀点，坐标不变，切到马克笔后隐藏。该项仅验证显示逻辑 |
| [Android 独立 AAR](../../../../../verification/sdk_android_ink/README.md) | 通过。模拟器收到 unsupported / deviceUnsupported，初始和禁用配置共两次通知，恢复计数为零。检查主线程、回调副本、去重、退订、关闭和单笔提交撤销 |
| NearHub Android | 旧版包装脚本要求 `assets/axiom-font.otf`，无法通过无内置字体的 SDK 2 安装预检。单独校验 manifest 文件哈希，使用同一脚本的 NDK 探针在模拟器加载 SO、创建及关闭会话通过 |
| [Windows 平台无关测试](../../../../../verification/sdk_controller/windows_ink_options_test.cpp) | macOS 上 C++20 测试通过，覆盖回退原因、重复恢复去重、跨派发累计、笔型与时序 |
| Windows 消费头 | macOS Clang 对 C11 和 C++20 订阅示例做语法检查通过，未链接 Windows DLL |
| [Windows DLL 外部消费者](../../../../../verification/sdk_controller/windows_board_ink_test.cpp) | 已补注册、重入拒绝、重试、事件去重、配置及退订断言。新增用例尚未在 Windows 上编译运行 |
| 真机回调与提示点 | S65 本轮连接超时。S65 和 Windows 实屏上的提示点、恢复计数及退订仍待验证 |

复测以同一批 JS、声明与原生适配器为准。依次测试两种圆头笔、变宽和透明度、马克笔、关闭与重启加速、解绑重挂、切板与关闭。检查笔盘仅在已就绪且笔型适用时显示绿色小点。模拟预览层故障，核对回退提示、恢复计数和一次落笔一次撤销。Windows 在所有者线程派发并验证回调重入拒绝。S65 使用画板内刷新，保持普通系统交互。
