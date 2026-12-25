# Axiom 笔迹加速长稳测试

测试独立于 Demo 和产品。Windows 使用公开 C ABI、真实子 HWND 和系统合成指针，Android 使用 AAR 的
`AxiomAndroidSession` 与 `AxiomCanvasView`。只操作新建的临时文档。测试包带运行程序和报告脚本，无需源码及编译环境。

## 跨端画板负载

[RN iPhone、iPad、Android 和 Chrome 的统一入口](board/README.md) 支持设备发现、并行执行、累积大画板、对象编辑、
快照恢复和独立复测。通过 `--profile board` 或 `--matrix` 选择。移动端使用独立的测试应用。
原生笔迹专项测试使用下面的入口，Android 可加 `--adb-port`。

## 用测试包跑 10 分钟

将对应 ZIP 完整解压到可写目录，在解压目录运行。使用 Python 3.10+，仅依赖标准库。
运行前记下设备、系统、显示分辨率及刷新率，使用相同设备配置做版本对比。

**Windows x64**　在 Windows 10 1809 及以上的交互桌面执行，推荐 Windows 11。请用专用测试机，
保持桌面解锁、显示器开启，主屏至少 800 × 600。无需管理员权限。不要在非交互 SSH 会话直接启动 EXE。
需要远程发起时，通过已登录用户的交互会话启动命令。测试期间让窗口保持前台，避免触碰或遮挡。

```powershell
py -3 run.py --platform windows --duration 10m
```

默认交替测试笔和手指。可用 `--input pen` 或 `--input touch` 切换主书写输入，双指缩放和橡皮擦检查仍用触摸。
鼠标仅在显式指定 `--profile continuous --input mouse` 时移动真实系统光标并发出鼠标事件。
该模式用 `SendInput` 发送绝对移动。每 16 笔的首笔校验用波浪线，检查预览和提交后的波峰、波谷，排除只连接首尾的直线，并在整组撤销后核对画面已清空。
画布外命中、丢失前台、按住 Esc 均会中止测试。普通窗口和限于测试区域的透明批注窗口都使用同一个 DLL。
这里覆盖的是 WPF 所用的 SDK 路径，WPF 工具栏和 RNW Shell 可另外运行各自的集成测试。

**朗国 S65**　在装有 Android Platform Tools 的电脑上运行，USB 或已授权的无线 ADB 均可。
设备应已解锁，`adb devices -l` 中显示为 `device`。测试包会安装或更新独立调试 APK
`dev.mostorm.axiom.inksoak`，不更改 Demo、产品应用、锁屏设置和系统签名。

```sh
python3 run.py --platform android --device S65 --duration 10m
```

`S65` 只匹配唯一在线且 `ro.product.name` 为 S65 的设备。多台设备时改填明确的 ADB 序列号。
默认要求 SDK 报告 S65 画布加速就绪。只使用 `surface`，不请求全屏接管的 `region`。
按 Ctrl+C 中断时只停止该测试程序。ADB 断开时本地报告判失败，设备若仍在运行可重新连接后执行
`adb -s SERIAL shell am force-stop dev.mostorm.axiom.inksoak`。测试事件只注入自己的画布。
普通 arm64 Android 必须显式传 `--expect fallback`，通过结果仅代表回退路径。

## 负载与验收

| 参数 | 行为 |
| --- | --- |
| `--profile mixed` | 默认。10 分钟循环，前 3 分钟画曲线、圆、折返，之后每分钟依次测短笔和点按、样式、工具和开关、缩放平移、双笔、历史与生命周期。短于 10 分钟按比例压缩 |
| `--profile continuous` | 连续多笔叠加，每 16 笔用撤销还原，控制文档规模 |
| `--profile lifecycle` | 重复写入后重绑画布、关闭重开、切换前后台。Android 加测 Activity 重建，Windows 加测透明批注窗口开关及书写 |
| `--duration 2h`、`8h`、`24h` | 常规、全天和长时间负载。接受 10 秒至 24 小时。极短运行仅用于检查环境，可能未覆盖必要场景 |
| `--min-cycles 1000` | 每种生命周期事件至少完成 1,000 次，未达到判失败。仍按时长结束，建议搭配 `--profile lifecycle --duration 8h` |
| `--output PATH` | 新建专属目录，默认 `out/ink-soak/<UTC 时间>-<运行 ID>`。拒绝覆盖已有结果 |

- 每笔核对对象增量、活动触点、已呈现代次。取消要求文档代次保持不变。并发一次计两笔，取消计零笔。
  混合负载逐次撤销到空画布，另测重做和擦除撤销。累计提交数不等于最终画布上的对象数。
- 默认设置应自动启用，仅限圆头笔，颜色及透明度跟随画笔，显示和隐藏延时为零，正式呈现后交接。
  定期插入直线检查，在样式阶段调整笔宽、颜色和透明度。切换马克笔和主动关闭作为负例。
  Windows 在 SDK 宿主暂不处理后半段输入时抽取独立画层像素，蓝色校准直线额外检查抬笔交接及红色正式笔迹。
  S65 用 PixelCopy 对画布中心垂直采样，检查书写和抬笔后两次结果，透明度容差 3/255，宽度容差 3 物理像素。
  抽查统计只代表这些检查，未抽查的笔迹单列。S65 多指会走普通画布路径。
- 约每 5 秒记录进程内存、CPU 累计时间、线程、句柄或文件描述符。Windows 读取 Private Usage 和
  可选 WDDM GPU 专用内存，Android 使用 PSS 和系统报告的图形内存估算。缺失或零值不证明未使用 GPU。
- 发现输入拒绝、丢笔、重复提交、预览错误、超时、恢复超过 2 秒、期望硬件未就绪、证据不完整等情况判失败。
  35 秒没有完成操作即由主控停止，资源心跳不能掩盖卡死。设备掉线后保留已收到的证据。
  同一直线正例首尾各至少 20 次时比较呈现 P95，末段超过首段 20% 标为复核项。
  跳过首个 10 分钟窗口后，同一场景资源中位数连续四轮上升也提示复核。
- 记录的提交和呈现时间包含注入抬笔、SDK 回读和轮询成本。真实笔尖到屏幕的延迟及物理屏幕黑块需要实屏录像。
  锁屏唤醒由现场单独验证，脚本不解锁设备。软件触控不能替代真笔、实际面板和固件验证。

加速通知按会话统计 `reason` 和 `recoveryCount`，活动重建沿用原会话计数。计时器检测到的等待单独统计。
旧版 Windows SDK 未声明笔迹事件时只报告轮询，恢复计数明确显示未提供。
支持 `axiom_windows_ink_begin` 的 Windows SDK 在整个测试 UI 线程上使用一次复用范围，
启动记录中 `inkScope` 为 true。每次重开仍关闭旧会话并检查新会话的默认设置和空文档。
第一次打开批注窗口会初始化第二套独立的输入和绘图资源。比较句柄趋势时请同时检查后续重开轮次。

结束后查看 `report.html`、`summary.json`、`run.json` 和 `events.jsonl`。退出码 0 表示该模式的检查通过，
失败返回非零。可用 `python3 report.py PATH` 从原始数据重新生成报告。Windows 另保留 `probe.log` 和
`probe.jsonl`。Android 设备端原始记录在应用私有目录 `files/<运行 ID>.jsonl`，可通过
`adb -s SERIAL exec-out run-as dev.mostorm.axiom.inksoak cat files/ID.jsonl` 取回。

在导航阶段，Windows 和 Android 都会在每次双指操作及后续书写结束后检查镜头是否回到起始值。
缩放命令使用绝对比例，平移量按当前位移减去起始位移计算。Android 的 3 秒提交或呈现超时会记录对象数、
活动触点数、文档代次、已呈现代次、首次观察到提交的时间和镜头位置。若提交时间为 -1，探针尚未同时观察到预期对象数和触点清零。

## 从仓库构建

在仓库根目录执行。复用锁定的 Native SDK 和预构建依赖，脚本不修改 SDK。构建归档时目标 ZIP 必须不存在。
清单校验失败请检查安装目录是否完整、与 SDK 构建记录是否一致。不要在原 SDK 目录中直接执行 Gradle 构建。

**Windows**　将已发布的 Windows SDK 完整解压到独立目录，或使用已验证的 Windows x64 Native SDK 安装目录。
需要仓库的 nlohmann-json 头文件及 x64 MSVC 开发者终端，交叉编译时加 `--zig /absolute/path/to/zig`。

```powershell
py -3 verification/sdk_ink_soak/bundle.py --sdk "$env:WINDOWS_SDK" --output out/ink-soak-windows.zip
```

**Android**　使用 JDK 17、Gradle 8.13、Android SDK 36、NDK 27.2.12479018、CMake 3.22+。
使用支持 `subscribeInkPreview` 的当前 Android SDK，已有匹配版本的 AAR 可以直接运行后半段。开发用 SDK 打包时需要干净构建的 native-manifest.json。

```sh
python3 tools/release/build_native_sdk.py --target android-arm64-v8a --ndk "$ANDROID_HOME/ndk/27.2.12479018" \
  --build out/ink-build --output out/ink-install
mkdir -p out/ink-aar/lib/arm64-v8a
cp -R sdk/android out/ink-install/include out/ink-aar/
cp out/ink-install/lib/libaxiom.so out/ink-aar/lib/arm64-v8a/
gradle -p out/ink-aar/android assembleRelease
AAR="$PWD/out/ink-aar/android/build/outputs/aar/axiom-android-release.aar"
gradle -p verification/sdk_ink_soak/android -PaxiomAar="$AAR" assembleDebug
APK=verification/sdk_ink_soak/android/build/outputs/apk/debug/axiom-ink-soak-debug.apk
python3 verification/sdk_ink_soak/bundle.py --sdk out/ink-install --apk "$APK" --output out/ink-soak-android.zip
```

源码直接启动时分别使用 `--exe PATH` 或 `--apk PATH` 指定测试程序。主控及报告的离线单元测试如下。

```sh
python3 -m unittest discover -s verification/sdk_ink_soak/tests
```

## Windows 画板背景对照

在交互桌面先执行 30 秒预检，再执行一次 600 秒对照。每次指定新的输出目录。

```powershell
py -3 run.py --platform windows --profile background --input both --duration 30s --output out/background-preflight
py -3 run.py --platform windows --profile background --input both --duration 600s --output out/background-600
py -3 report.py out/background-600
```

同一个普通 HWND 和临时文档依次切换 `plain`、`dots`、`grid`。三种模式使用 NearHub Windows 画板「浅色点阵」
的底色 `#F8F9FB` 和纹理色 `#D9DEE7`，对应菜单中的「无纹理」「浅色点阵」「方格」。通过产品使用的 SDK
背景命令设置，检查文档回读、已呈现代次及实屏像素。探针占用主屏工作区，在中心重复两次直线、两次曲线和一次
双指平移缩放。混合输入交替使用笔和触摸书写，书写后撤销，导航后恢复镜头。直线保留 Windows Ink 加速层和
正式笔迹交接检查，预览对比色在计时前一次性配置。每种背景统计完整落入稳态窗口的动作，排除切换、预热和越过窗口末端的动作。

`summary.json` 的 `backgroundModes` 包含每种模式的耗时分位数、长延迟样本数、最慢动作及其原始序号。
导航更新耗时包含固定注入节拍、消息处理和 DWM 同步等待，以 >50 ms 和 >100 ms 计数。
用这些结果比较同设备、同负载下的长延迟。测量面板掉帧和笔尖到屏幕的延迟时，使用实屏采样。
