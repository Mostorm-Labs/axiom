# 框选松手后主线程停顿

普通 Web SDK `1.0.0.0`，干净的 `39259d71`，Apple M2、Chrome 158、ANGLE Metal。恢复仓库的 1,000 个密集矩形快照，把画板移到工具栏外，在 1000 × 650 CSS 像素、DPR2 的窗口用真实浏览器鼠标拖框。每次以全新浏览器上下文打开同一个正常 Demo。观察代码提供现有快照、记录受信任的松手事件、DOM 状态文本、rAF 与浏览器 long task；主测量沿用未经插桩的 SDK。选中数量与文档总数在画面有刷新机会后经公开 SDK 独立核实。[图形布局与快照](../../g5-complex-scale/matrix/objects-1000-dense/fixture.json)

| 框内选中数 | 独立测量次数 | 松手到 DOM 显示新选中数量 | 期间最长的单次主线程任务 |
|---:|---:|---:|---:|
| 11 | 2 | 1.54–1.59 s | 1.51–1.55 s |
| 55 | 2 | 1.48–1.53 s | 1.45–1.48 s |
| 187 | 3 | 1.53–1.59 s | 1.48–1.55 s |

这七次中，每次在松手后都出现了超过一秒的主线程长任务，浏览器无法正常绘制下一帧。选中数量从 11 增加到 187，三组耗时仍落在相近范围。测量从浏览器实际交付松手事件开始，状态 DOM 后的第一次 rAF 代表下一次绘制机会。未测物理显示器扫描时间。[11 个](small.json) · [55 个](medium.json) · [187 个](large.json)

单独的 187 对象诊断在同步 Web→WASM 调用边界计时，`pointer` 的 `phase=2`（Up）本身占 1,455.7 ms，之后的 `frame` 调用为 34.8 ms。停顿已定位到松手处理内部。该路径在发布选区前查询区域命中，再清理临时表面并重建选区轮廓；单个桥接调用的耗时不能区分各内部函数的占比。[诊断数据](bridge.json) · [区域选择松手路径](../../../../../runtime/interaction/src/canvas_region_selection.cpp#L401)

为区分命中计算与浏览器图形调用，又单独追踪了预览 canvas 的 WebGL 调用。首轮选中 187 个对象，Up 的 1,548.5 ms 中，有 1,544.0 ms 花在同一次同步 `getParameter(0x8B9B /* IMPLEMENTATION_COLOR_READ_FORMAT */)` 中。这定位了主线程实际等待的位置。该查询也可能在等之前排入的 GPU 工作，现有测量不能把全部时间归入查询自身的计算。在同一 Runtime 改选 55 个对象时未再捕捉到同样的慢查询。重现条件应保留恢复画板后的首次框选。[WebGL 调用、参数和栈](repeat.json)

## 复现

在仓库根运行。设置 `AXIOM_DEMO_URL` 指向配套 HTTPS Demo 的 `example.html`，`PLAYWRIGHT_ENTRY` 指向本机 Playwright 的 `index.mjs`，`CHROME_EXECUTABLE` 为 Chrome 可执行文件。

```sh
suite=verification/evidence/performance/g5-perceptible-stalls/selection
fixture=verification/evidence/performance/g5-complex-scale/matrix/objects-1000-dense
mkdir -p out/perceptible
node "$suite/marquee.mjs" "$AXIOM_DEMO_URL" "$fixture" large 3 out/perceptible/large.json
node "$suite/marquee.mjs" "$AXIOM_DEMO_URL" "$fixture" small 2 out/perceptible/small.json
node "$suite/marquee.mjs" "$AXIOM_DEMO_URL" "$fixture" medium 2 out/perceptible/medium.json
TRACE_BRIDGE=1 node "$suite/marquee.mjs" "$AXIOM_DEMO_URL" "$fixture" large 1 out/perceptible/bridge.json
WARM_REPEAT=1 TRACE_BRIDGE=1 node "$suite/marquee.mjs" "$AXIOM_DEMO_URL" "$fixture" large 1 out/perceptible/repeat.json
```

## 修复后复测

从修复版本构建正常 Web SDK 后，将 `AXIOM_EXPECTED_REVISION` 指向该构建的提交。用 `CHECK_OVERLAY=1 WARM_REPEAT=1` 跑上面的 `large` 用例。这会在同一画板上连续框选两次，核对选中数量、隐藏预览画布在松手时的 WebGL 调用，以及松手到状态文字更新的时间。原生用例 `G5MarqueeSceneReuse` 核对拖动和松手时的像素，以及场景内容变化时的缓存失效。
