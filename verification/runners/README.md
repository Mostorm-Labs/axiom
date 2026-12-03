# Runners（reserved）

Native、reference、WASM 和平台 runner 的接口与生命周期由 `GT-G0-03..GT-G0-13` 建立。
`GT-G0-01` 不在此处实现 runner 行为。

## 长距离局部擦除与连续导航

`g5/erase_navigation_matrix.mjs` 在真实 Chromium 中导入指定的诊断板。
每组从独立的画板实例开始，再执行平移、缩放、平移、反向缩放、平移。
40 组覆盖擦除刚松手、擦除已提交和仅保留导入历史，分别从放大或缩小起步。
缩放和平移之间使用紧接、约 145 毫秒停顿或等待同一镜头的正式精绘回执。
鼠标手形工具覆盖四组，其余使用连续滚动和快速甩动的输入节奏。

```sh
node verification/runners/g5/erase_navigation_matrix.mjs \
  https://127.0.0.1:4461/example.html \
  /path/to/board.axiom-debug /path/to/gesture.json out/erase-navigation
```

轨迹文件提供 `{"diameter":18,"points":[[x0,y0],[x1,y1]]}`。
点使用画板世界坐标，直径使用逻辑像素。最后可加用例名正则表达式，仅复测所选组合。
默认 DPR 为 2，可用 `G5_DPR` 设定。默认用合成触点擦除，`G5_ERASE_INPUT=mouse`
可改用鼠标。可用 `AXIOM_PLAYWRIGHT_MODULE` 和 `AXIOM_CHROME` 指定本机浏览器工具。
鼠标默认按固定节奏发送移动样本。设 `G5_ERASE_PACING=acknowledged` 可在每次
移动收到浏览器确认后发送下一次。
诊断原板和包含私有画板数据的输出留在本地。

`matrix.json` 给出每组实际镜头、操作回执、主线程长任务和合成画面变化。
各组原始记录保留输入、已提交镜头和正式精绘回执。画面变化计数用于定位可能卡顿的阶段，
应结合回执、场景覆盖和像素对照复核。合成触点和滚轮覆盖 Web 事件路径，
物理触控板惯性和硬件采样需要在对应设备上验证。
