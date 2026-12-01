# 背景绘制命令计数

基线为 `39259d71`。导航合成在绘制内容瓦片和保留图像之前调用一次当前相机的背景绘制函数。计数器直接调用同一个生产函数 `drawReferenceBackgroundToSkCanvas`，统计其发给 Skia 的 paint、rect、oval 和 points 命令。空白画板、左上角世界原点固定、图案不透明度 0.52。每个组合单独计数，共 60 组。此计数器没有像素设备，适合核对命令量。它不测栅格耗时、GPU 提交数、实际着色像素或端到端帧时间。[合成调用点](../../../../../../runtime/render/src/skia_navigation_tiles.cpp#L217) · [背景绘制](../../../../../../runtime/render/src/skia_headless_backend.cpp#L960)

1920 × 1080 CSS 像素、50% 缩放、DPR4 下，每次背景绘制都有一次底色清屏。点阵另有 14,904 个圆，网格另有 254 条线，羊皮纸另有一个全视口纹理矩形，横线纸另有一个纹理矩形和 92 条线。同一逻辑尺寸下，DPR2 与 DPR4 的命令数相同，DPR4 的视口物理像素面积是 DPR2 的四倍。圆和线的数量还随视口和缩放改变。密度控制以 24 世界单位为起点倍增，约束单轴跨度最多为 512 步。包含循环的两个边缘余量后，按源码计算的输入上界为 514 × 514 个圆；这仅是上界。[60 组原始计数](counts.csv)

同尺度平移时，导航可在完整绘制背景后把包含纸纹的不透明旧帧绘回重合区域。若试验只绘暴露区域，需要先证明哪些目标像素会被有效的不透明旧图完全覆盖。旧图扩展出的空白、透明世界瓦片下方、分数位移导致的线性采样边缘，以及有抗锯齿或遮罩的合成边界，都需保留应有的背景。原有 alpha 规则、世界坐标原点与缩放抽稀规则仍适用。当前实验没有验证这种裁剪的像素正确性或收益。缩放后旧图的纸纹密度可能过期，主线改用透明内容瓦片叠到新相机背景上。[保留图资格与组合](../../../../../../runtime/render/src/skia_renderer.cpp#L947)

在 macOS 原生 Ninja 构建上复现。构建目录需已用仓库锁定的 Skia SDK 编译 `axiom_render_skia_surface_provider_tests`。脚本从该目录取现有编译和链接参数，校验并重新编译基线背景实现，将产物写入指定的临时目录。从仓库根目录运行以下命令。

```sh
probe=verification/evidence/performance/g5-material-surface-review/rebase-39259d71/background
python3 "$probe/reproduce.py" "$AXIOM_NATIVE_BUILD" out/g5-pattern-counts
cmp "$probe/counts.csv" out/g5-pattern-counts/counts.csv
```

## 同一 Metal 目标上的暖帧耗时

Apple M2 MacBook Air，macOS 27.2.1。固定 1920 × 1080 CSS 像素、DPR2、50% 缩放，在同一块 3840 × 2160 N32 离屏表面上仅绘制背景。每种背景使用相同的 0.75／0.375 CSS 像素逐帧平移。每组预热 8 帧，随后记录 24 帧。正序为纯色、点阵、网格、横线纸、羊皮纸，反序相反。表内单位为毫秒，p50 为中位数，p95 取排好序的第 23 个值。

| 背景 | 正序 p50 | 正序 p95 | 反序 p50 | 反序 p95 |
| --- | ---: | ---: | ---: | ---: |
| 纯色 | 0.364 | 0.395 | 0.276 | 0.297 |
| 点阵 | 4.861 | 6.257 | 4.947 | 7.376 |
| 网格 | 0.912 | 2.079 | 1.182 | 1.645 |
| 横线纸 | 1.186 | 2.142 | 1.073 | 2.247 |
| 羊皮纸 | 0.546 | 0.614 | 0.601 | 0.909 |

每帧从启动背景绘制计到现有 `NativeMetalTarget::present()` 的 `flushAndSubmit(GrSyncCpu::kYes)` 返回，包含 CPU 提交和 GPU 完成等待。计时区间排除了计划构造和读回。点阵在两个次序中耗时最高；如果要先优化一个背景，该视口和缩放下值得优先验证点阵批量绘制。复合笔迹、透明内容瓦片、浏览器合成、显示刷新与首次创建纸纹的成本需另外测量。[240 个逐帧样本](metal-timing.csv) · [Metal 实验程序](metal_background.cpp)

在前述构建已编译 `canvas_runtime_render` 且配置了 `axiom_canonical_prepared_body_tests` 的情况下，从同一工作目录运行。输出随硬件和系统负载变化。

```sh
python3 "$probe/reproduce.py" --build-metal "$AXIOM_NATIVE_BUILD" out/g5-background-metal
out/g5-background-metal/background_metal > out/g5-background-metal/metal-timing.csv
```
