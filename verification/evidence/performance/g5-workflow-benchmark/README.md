# G5 Web 交互卡顿基准

这套基准测用户操作到画面反馈的等待时间，也检查操作是否真的生效。入口是 `run.py`，运行时逐组启动 Chrome。测量使用正常 Web SDK 的公开入口、浏览器输入事件和 Chrome 合成画面。SDK 的文档、选区、历史与绘制继续由各自的 Runtime 模块负责。

各场景已采用的优化、仍可复现的停顿以及下一轮对照方法见[优化策略与卡顿风险](strategy-and-risks.md)。

| 套件 | 可重复的操作 | 有效样本所需证据 |
| --- | --- | --- |
| 写后导航 `ink.mjs` | 真实笔输入抬起，紧接着放大、缩小、横移、纵移、手形拖动；另支持两指捏合和等待笔迹呈现后的对照 | 文档恰好增加一笔，笔型正确，最终相机正确，合成画面上的色标移到对应位置 |
| 视口 `viewport.mjs` | 两指张开放大、合拢缩小、两指同向斜移、手形工具斜向拖动再折返 | 输入已交付，接触均结束，请求和提交的最终相机吻合，文档代数、对象数、选区保持一致，画面像素发生位移 |
| 对象 `objects.mjs` | 单选不同对象后拖动，组合选择后拖动，矩形框选后整体拖动 | 目标 ID、选区成员、位移、文档代数和相机符合操作预期，并有合成画面变化 |

## 运行

准备同一构建的 SDK、WASM 和资源，按仓库的 HTTPS Demo 流程启动。需要 Python 3.9+、Node、Playwright 和 Chrome。`PLAYWRIGHT_ENTRY` 可指向已有 Playwright 安装的 `index.mjs`，`CHROME_EXECUTABLE` 可指定 Chrome。传入 SDK 的完整源码提交号，运行器会与构建自报的版本比对。为保证时间可比，避免在同一台机器上并行压测或编译。

```sh
suite=verification/evidence/performance/g5-workflow-benchmark
python3 "$suite/run.py" --url "$SDK_URL" --revision "$REVISION" \
  --profile smoke --repeats 1 --out out/workflow-smoke
python3 "$suite/run.py" --url "$SDK_URL" --revision "$REVISION" \
  --profile matrix --repeats 2 --out out/workflow-matrix
python3 "$suite/triage.py" out/workflow-matrix/index.json --threshold-ms 250
```

可用 `--suites ink viewport objects` 的子集选择复测范围。`--out` 指向新的输出目录，`index.json` 记录每组结果路径和退出状态。仓库随附 100、1,000 和 10,000 对象的混合板，默认直接使用，也可用 `--mixed-fixture` 选择其他同格式目录。密集矩形、稀疏矩形、长笔迹和百万笔点快照复用已有数据。

对比首次补绘和同一区域的复用，可在同一次打开的画板内测两次相同缩小。运行器在两次测量之间用反向捏合回到原相机，核对两次结束相机一致，分别记录 `first` 和 `revisit`。

```sh
node "$suite/viewport.mjs" --base "$SDK_URL" --revision "$REVISION" \
  --fixture "$suite/fixtures/mixed-10000" --gesture pinch-out \
  --return-and-repeat --repeats 2 --out out/workflow-zoom-revisit
```

## 读数

- **首个可见变化**从第一条导航或移动输入算到首次有意义的画面变化。写后导航追踪色标。视口用 240 × 150 的合成采样，至少 0.1% 的像素有一个通道变化超过 8 级才计为一帧。对象测试用图像差分，轮廓和对象本体均计入。
- **拖动中最长画面空窗**包含第一次反馈前及最后一次反馈到松手前的等待。**rAF 间隔**反映浏览器多久能再次运行帧回调。两项保留各自时间线，同一次操作可能同时触发两项。
- **输入时序**用实际交付事件计时。视口用例从宿主发送十次目标间隔 32 ms 的移动并逐次等待浏览器确认，处理变慢时手势实际时长会拉长。`maxInputAckMs` 同时包含浏览器处理和自动化往返。写后另记笔抬起到首个导航输入的间隔，可检查手形工具切换开销。
- `triage.py` 默认列出至少一次达 250 ms 的指标，报告越线次数和全部样本范围。250 ms 是本轮挑选明显卡顿的阈值。一次异常应在全新上下文复测，缩小和平移分别记录，也保留同对象数不同密度、同操作不同笔型的对照。缺少最终位移或语义校验失败的条目保留为待核实。
- PNG 和采样来自桌面 Chrome 合成器。浏览器可以合并或跳过采样。失去有效像素样本时应单独说明，并可用 `viewport.mjs --camera-only` 重跑，观察关闭截图后的帧回调、输入确认和相机提交。物理触屏、原生后端及面板显示延迟需要在相应设备另测。
