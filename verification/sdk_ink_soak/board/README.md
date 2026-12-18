# 跨端画板长稳测试

从仓库根目录执行。使用同一次提交的 Web SDK、Android 和 iOS 安装目录。控制器和 Demo 都来自公开入口。
测试另建应用 `dev.mostorm.axiom.boardsoak`，启动时占用前台，在独立会话创建画板。不要把同一台设备的
USB 和无线地址同时加入任务。原 Demo 不参与自动重启。测试应用在启动时保持屏幕点亮，完成时恢复原策略。

## 准备

1. 依照 `demos/react-native/README.md` 准备 Android、iOS 和 Web 三个宿主，使用 `--native-install`
   指定对应平台的 SDK。iOS 需要设备和模拟器两份安装目录。安装验证依赖 `npm ci --prefix verification`。
2. 从同一版 Web SDK 组装 RN Web，使用含局域网 IP 的开发证书启动 HTTPS。私钥放在站点以外。
3. 在 Chrome 中通过画布输入和公开剪贴板接口生成矩形、25 个同层矩形、分组和圆头笔迹。
   每次换 SDK 提交后重新生成。版本和提交号不匹配时测试拒绝启动。

```sh
node demos/react-native/hosts/web/build.mjs "$AXIOM_WEB_SDK_DIR" out/board-web
python3 demos/web/serve.py --directory out/board-web --host 0.0.0.0 --port 4876 \
  --tls-cert "$AXIOM_DEMO_TLS_CERT" --tls-key "$AXIOM_DEMO_TLS_KEY"
```

在另一终端执行。`URL` 使用上一步的 HTTPS 根地址。可通过 `CHROME_EXECUTABLE` 指定本机 Chrome。

```sh
SOAK=verification/sdk_ink_soak
node "$SOAK/board/fixture.mjs" "$URL" out/fixtures.json
python3.12 "$SOAK/run.py" --list-devices
python3.12 "$SOAK/run.py" --list-devices --adb-port 5037 --adb-port 5046
```

在 `out/` 中为每个平台生成单独的宿主副本，使用各自已准备好的依赖。
iOS 沿用本机已配置的开发团队。工程不会自动注册设备、改动开发者账号或部署产品应用。
iOS 与 Android 实际运行的是 Release JS。Android 仅为测试包启用 run-as 读取应用私有证据。
刷新 JS 时可在相同目录加 `--refresh-js` 后重新构建。修改原生或依赖时需另建输出目录。

```sh
python3.12 "$SOAK/board/stage.py" android out/board-android --fixtures out/fixtures.json
(cd out/board-android/android && ./gradlew :app:assembleRelease -PreactNativeArchitectures=arm64-v8a)
python3.12 "$SOAK/board/stage.py" ios out/board-ios --fixtures out/fixtures.json --team "$IOS_TEAM"
xcodebuild -workspace out/board-ios/ios/AxiomSdkConsumer.xcworkspace \
  -scheme AxiomSdkConsumer -configuration Release -sdk iphoneos \
  -destination 'generic/platform=iOS' -derivedDataPath "$PWD/out/board-derived" build
```

## 执行

桌面 Chrome 采用 Playwright 隔离上下文，仅在测试页替换宿主入口。SDK、画布和组件仍来自正式构建。
移动端可指定 `--apk` 或 `--app` 安装独立测试程序，已有同版时可省略。iOS 需 Xcode 和配对的开发设备。
设备应保持解锁。通过已授权的 ADB 端口或设备名称指定目标。清单只枚举，不自动连接设备。

```sh
python3.12 "$SOAK/run.py" --platform web --profile board --url "$URL" \
  --fixtures out/fixtures.json --duration 40s --objects 100
python3.12 "$SOAK/run.py" --platform web --profile board --url "$URL" \
  --fixtures out/fixtures.json --layout flat --objects 10000 --duration 10m --output out/flat-10k
python3.12 "$SOAK/run.py" --platform android --profile board --device "$SERIAL" --adb-port 5046 \
  --apk out/board-android/android/app/build/outputs/apk/release/app-release.apk --duration 10m
python3.12 "$SOAK/run.py" --platform ios --profile board --device "$IPHONE" \
  --app out/board-derived/Build/Products/Release-iphoneos/AxiomSdkConsumer.app --duration 10m
```

### iOS 设备日志采集

主控每次用 `devicectl device copy from` 读取本次运行的 `Documents/<运行 ID>.jsonl`。
如需 USB 只读回退，使用已配对设备的硬件 UDID，并将 `AXIOM_IOS_DEPLOY` 指向本机已有的
`ios-deploy` 可执行文件。设备名称和 CoreDevice UUID 只走原有的 devicectl 路径。

```sh
AXIOM_IOS_DEPLOY=/absolute/path/to/ios-deploy python3.12 "$SOAK/run.py" \
  --platform ios --profile board --device "$IPAD_UDID" --duration 6m --objects 10000
```

启用后，每次复制失败或超时时，主控只对同一 UDID 和测试包尝试一次 USB 下载，下次轮询仍先用 devicectl。
`collection.jsonl` 保留每次读取的通道、字节偏移、耗时和错误。主控只追加完整行，运行 ID 不匹配、
重复启动、已采集内容被截断或改写都会判失败。两条通道共享 70 秒进度时限，资源采样与重试不重置计时。
若最终采集失败，保留主控的 `run.json`、`events.jsonl` 和报告。设备上的有限时长任务仍可能继续，
可另行只读取回同一运行的文件复核，保留两个结果。

### 多端执行

将下面示例另存为 `out/targets.json`，改为实际地址、设备名和安装包路径。所有路径相对当前工作目录。
同一 ADB 服务有多台同型号设备时选完整序列号。保留原始结果目录，失败设备可以单独复测。

```json
[
  {"name":"phone","platform":"ios","device":"Phone","app":"out/board-derived/Build/Products/Release-iphoneos/AxiomSdkConsumer.app"},
  {"name":"tablet","platform":"ios","device":"Tablet"},
  {"name":"pixel","platform":"android","device":"Pixel_7","port":5046,"apk":"out/board-android/android/app/build/outputs/apk/release/app-release.apk"},
  {"name":"chrome","platform":"web","url":"https://192.168.1.20:4876/","fixtures":"out/fixtures.json"}
]
```

```sh
python3.12 "$SOAK/run.py" --matrix out/targets.json --objects 10000 --duration 10m --output out/first
python3.12 "$SOAK/run.py" --profile board --platform android --name pixel --device "$SERIAL" \
  --adb-port 5046 --duration 10m --objects 10000 --output out/retry
python3.12 "$SOAK/board_report.py" out/first --retry out/retry/pixel --output out/combined
```

### 历史版本对照

使用两个含 `run.json` 和 `events.jsonl` 的单设备目录。下面命令只读两份原始记录，向一个新目录写入
`report.html` 和 `summary.json`。只比较成功且运行 ID 不同的两轮，可跨 SDK 版本。普通多端汇总仍要求同一版本和提交。

```sh
python3.12 "$SOAK/board_report.py" out/current/chrome --baseline out/previous/chrome --output out/history
```

报告核对平台、设备名、布局、目标数量、时长、缓存档位、导航轨迹、组数及稳态操作种类。
单端默认名 `web` 和矩阵名 `Chrome` 视作同一浏览器入口。两轮需使用同一台设备，保持相同的电源、
浏览器和后台负载条件。报告会显示各自的构建信息、操作次数、分阶段 P95 和差值，不能据此确定性能变化的原因。
缺少目标规模验证的旧单层记录无法作为基线。失败记录保留，单独复测使用 `--retry`。

## 负载与结果

- 默认使用 `--layout grouped`。达到 100 和 1,000 之后，每批加入 25 个矩形和一个组，尾数用单个矩形补齐。
  5,000 和 10,000 统计所有文档对象，包含组。`--layout flat` 始终在根层按 25 个一批粘贴，尾数用单个矩形补齐。
  两种模式都不会自动切换布局或降低目标。`--objects` 支持 100～10,000，`--cache` 可固定平台支持的缓存档位。
- 先验证外观、缩放、移动、复制删除、历史、笔迹、连线、表格和便签。依次切换背景，平移缩放时核对代次和撤销状态。
  Snapshot 导入新会话后校验文档身份、空撤销栈、表格和连线、背景及同一端的 PNG 字节，再写入一次并撤销重做。
  在 Android 上核对两个控制器的加速状态、原因、恢复计数、启停和退订。硬件回退不得报告为加速通过。
- 每次导航从当前镜头平移并放大 12%，再恢复起始缩放和位移。每次适配内容后都以新的缩放为准。
  `navigation` 记录保留起始、放大和复位读数，复位的位置误差须小于 0.001 个逻辑像素。
  旧版脚本将倍率当成绝对缩放值，可能使镜头漂移。不要将旧轨迹与 `roundTrip` 轨迹合并比较或互相替代复测。
- 持续追加到目标规模，随后循环导航、粘贴笔迹、撤销重做和切背景。测试时长包括累积阶段，不含安装和初次挂载。
  目标规模下至少一次完整循环才能通过。操作停滞超过 70 秒、错误、记录不完整或版本混用会判失败。
- 单层模式在稳态计时结束后增加 `flatCheck`。在目标规模保存第二份快照，再粘贴 25 个对象、创建便签、编辑表格并撤销重做。
  在新会话恢复快照，依次回放 9 条本地操作，再重复投递首条。检查表格行数、前后 PNG、远端去重、无本地回发及空历史。
  最终回到目标对象数，记录 `flatVerified`。这步会增加实际运行时间，单独统计以免影响稳态 P95。
  同步验证使用公开控制器在两个会话间传递操作，未涉及云端持久化。
- Chrome 在脚本报告错误、控制器仍可用时尝试写入现场截图 `failure.png`、诊断板 `failure.axiom-debug`
  和文档内容图 `failure-content.png`。内容图按 20% 比例从 SDK 导出，便于在页面空白时检查文档。
  可用 Demo 的诊断导入功能打开，结合 `events.jsonl` 最后一条操作定位失败点。控制器尚未启动、画板正忙或浏览器崩溃时可能无法导出，
  以原始错误和 `browser.log` 为准。失败现场包含测试画板内容。
- `report.html` 和 `summary.json` 提供对比，每端保留 `events.jsonl` 和 `run.json`。首尾同负载 P95 或内存增长
  超过 20% 时提示复核。Android 记录 PSS，iOS 记录 phys_footprint，Chrome 记录 JS 堆，不能直接比较。
  `steadyActions` 分别汇总粘贴笔迹、撤销、重做和切背景。命令返回时间包含桥接，返回后等待时间逐条用
  `presentMs - commitMs` 计算，包含轮询。每种操作至少 40 次时，对比首尾等量样本，每段最多 100 次。
  各列 P95 不可相加。JS 帧回调和异步命令耗时不能代替端到端输入延迟、GPU 帧时间或真实硬件加速验收。
- 本测试用公开控制器驱动挂载的 AxiomDemo。移动端粘贴的是样本笔迹。输入链和预览像素使用上级目录的独立测试，
  RN 安卓真实 View 事件用 `verification/sdk_controller/android`，界面交互用 `verification/sdk_js/verify_react_native_demo_web.mjs`。
