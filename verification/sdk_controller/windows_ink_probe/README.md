# Windows Ink 试写工具

在支持 Direct3D 12 的 Windows x64 电脑上完整解压 ZIP，运行 AxiomInk/AxiomInk.exe。
保留同目录的 axiom.dll 和 icudtl.dat。试写内容只在本次会话中保留。

窗口使用 RNW 的原生 SDK 接口，便于单独验证笔迹加速。标题显示实际加载的 SDK
版本和提交。左上角显示 Windows Ink 已就绪后，用触笔或鼠标测试。若提示不可用，
画板仍能通过 Skia 书写。手指输入继续使用常规触控路径。

1. 用定宽圆头笔写几笔，再关闭加速比较延迟。蓝色对比预设使用 #0866FF、60%
   不透明度、落笔立即显示、正式画面接手后停留 80 毫秒。正式笔迹使用深色。
2. 分别调整显示延时和隐藏前停留（0–1000 毫秒），试短点按和连续书写。
   比较抬笔时开始计时与正式画面接手后开始计时。检查是否有残留或重复落笔。
3. 切换到钢笔、铅笔或马克笔，选择全部书写笔刷体验简化预览。激光笔保持原有路径。
   验证 Ctrl+Z 和 Ctrl+Y 分别撤销、重做一笔。
4. 选择 SDK 默认，恢复仅圆头笔、跟随笔刷颜色和不透明度、零延时、正式画面接手后隐藏。
   修改从下一笔生效。如果提示忙，请抬笔并等上一次交接结束后重试。

## 构建

该工具是独立的手工验证程序。产品演示仍使用[共享 RN Demo](../../../sdk/react-native/windows/README.md#canvas-input)
的「参数 → 笔迹加速」。两者都使用 [Windows Ink 会话命令](../../../docs/planning/sdk/windows-consumer-v1.md#windows-ink-preview-settings)。
这个工具不依赖 React Native，不能单独验证 RNW 界面、桥接或硬件延迟。

在仓库根目录运行。准备好仓库的核心依赖和含有 `native-manifest.json` 的 Windows x64 原生安装目录。
可使用 [RN 验证工作流](../../../.github/workflows/rn-sdk-release.yml) 的 `rn-native-windows-x64` 产物。
脚本校验安装包的版本、目标和文件哈希，并分别记录 DLL 和验证工具的源码提交。

在 Windows x64 Visual Studio 开发者命令行中使用 MSVC。

```powershell
python verification/sdk_controller/windows_ink_probe/build.py --install out/rn-native-windows-x64 --output out/AxiomInk.zip
```

在 macOS 上交叉编译时指定 Zig 发行包内的可执行文件（已用 Zig 0.14.1 验证）。

```sh
python3.12 verification/sdk_controller/windows_ink_probe/build.py \
  --install out/rn-native-windows-x64 --output out/AxiomInk.zip --zig /path/to/zig
```

输出使用新的 ZIP 路径。SDK 安装目录保持原样。开发测试包未签名。
