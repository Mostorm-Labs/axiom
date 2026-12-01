# 书写后连续导航

在普通 Web SDK 上恢复画板，再通过 Chromium 输入接口写一条包含 18 次移动的笔迹。圆笔、粉笔、蜡笔使用 Demo 的笔刷预设和对应版本。每个样本都有独立的浏览器上下文和 Runtime，运行器校验 SDK 的干净提交号、笔刷族、笔迹提交后的对象数和文档代数。

## 操作和计时

- 画板尺寸为 960 × 640 CSS 像素。轻量板只有一块用于观察画面的标尺。密集矩形板用仓库中的 1,000 或 10,000 对象快照，混合板用本目录生成的快照和资源。运行器额外画一个品红矩形作为标尺，然后在其外侧写入笔迹。结果的 `count` 是恢复时的对象数，`finalObjectCount` 还包括标尺和笔迹。
- 滚轮用例在真实笔事件的 `pointerup` 冒泡回调中连续派发六个 DOM wheel 事件，目标间隔 40 ms。放大和缩小固定焦点，分别测试横向、纵向平移。手形拖动包括切换到手形工具后的一次真实鼠标对角拖动。双指用例用 Chromium 的触摸输入，保持双指中心不动并改变间距。`upToNavigationMs` 包括松手处理、必要的工具切换和首个导航移动交付的时间。浏览器排队时，实际输入间隔可能偏离目标，见 `inputOffsetsMs`。
- Chromium 合成器输出的画面缩至 240 × 160。运行器跟踪标尺颜色像素的质心，并以超过 1.5 个采样像素的位移计为一次可见移动。`firstVisibleMs` 是从首个导航输入到首次可见移动的时间，`markerMovementMs` 给出了观测到的全部移动。结尾还核对标尺位置与最终相机变换的误差小于 3.5 个采样像素。笔迹落下和预览退场的颜色变化不会单独触发移动计数。
- 同时采集 rAF 和公共 `createAnchorLayer` 已提交视口。它们可区分“浏览器还在刷新但画板停在旧位置”和长时间缺少刷新机会。`navigationMaxRafGapMs` 取覆盖输入与画面位移窗口的最大相邻 rAF 间隔。这里测的是单机 Chromium 合成器，窗口内帧数是观察到的数量。物理显示延迟、真实手指输入、连续长笔迹和其他设备仍需单独测量。
- 默认在开始写字前等待初始呈现完成并空闲 1.2 秒。 `--transition immediate` 在松手后直接启动下一项操作，`--transition settled` 等笔迹提交并获得当前代数的呈现回执，再等 350 ms 后导航。每个样本都检查新增一条笔迹和预期相机方向；超时及断言失败会独立写入错误行。

## 运行

在仓库根目录用本机普通 Web SDK 的 HTTPS 服务运行。指定 `PLAYWRIGHT_ENTRY` 为可导入的 Playwright ESM 入口，`CHROME_EXECUTABLE` 为 Chrome 程序文件，`SDK_URL` 和 `REVISION` 为该服务的地址和完整提交号。macOS 使用 ANGLE Metal。计时应独占浏览器和系统图形资源。

```sh
suite=verification/evidence/performance/g5-workflow-benchmark
node "$suite/ink.mjs" --url "$SDK_URL" --revision "$REVISION" \
  --output out/g5-workflow/ink-dense.json --counts 0,1000 --dpr 2
node "$suite/ink.mjs" --url "$SDK_URL" --revision "$REVISION" \
  --output out/g5-workflow/ink-mixed.json --layout mixed \
  --counts 1000 --brushes round,chalk,crayon --gestures zoomOut --repeats 3
node "$suite/ink.mjs" --url "$SDK_URL" --revision "$REVISION" \
  --output out/g5-workflow/ink-controls.json --counts 1000 --brushes round \
  --gestures zoomIn,zoomOut,drag --transition settled
```

传入 `--fixture DIR --counts N` 可指定单个快照目录，运行器核对其对象数和文件摘要。也可用 `--fixtureRoot` 给整组快照指定父目录。`--append` 可在同版本输出中追加样本。`--gestures` 接受 `zoomIn,zoomOut,panX,panY,drag,pinchIn,pinchOut`，其中 pinchIn 表示双指张开后画面放大，pinchOut 表示双指收拢后画面缩小。[本轮结果](ink-results.json)
