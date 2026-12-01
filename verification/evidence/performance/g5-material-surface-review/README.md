# G5 性能复核与笔迹局部 surface 实验

2026-12-01 已在主线 `39259d71` 复测，新增同尺寸材质缓存对照、背景绘制计时和表格工具栏读取计数。[最新复核结果](rebase-39259d71/README.md)

基线为 2026-11-29 的 main `5e182016b40f416c7f8b5a92286f455a42f11ccf`。本次测了公开 Web SDK 的书写路径，并在 Apple M2 的原生 Metal 上对同一条笔迹做了局部 surface 对照。粉笔和蜡笔的高 DPR 活动预览都还有优化空间。擦后导航恢复、大文档接纳及整套差分验收仍需单独跟进。

## 主线 Web 书写

Chrome 158，ANGLE/Metal，1000 × 650 CSS 像素，笔宽 32。每个格子使用新页面，连画三笔，每笔 40 次移动，每次等待两次 rAF。表内是每次移动后首个 SDK frame 同步调用的 p95，每格 120 个样本。它覆盖 WASM 调用和返回解码；GPU 完成、屏幕扫描和真实笔尖延迟需要另行测量。[原始数据、采样程序与复现步骤](web/README.md)

| 图案 | DPR2 | DPR4 |
|---|---:|---:|
| 圆笔 round-handdrawn rev4 | 7.4 ms | 13.4 ms |
| 粉笔 chalk-compact-v1 rev3 | 1.9 ms | 2.9 ms |
| 蜡笔 crayon-wax-v1 rev3 | 0.9 ms | 3.5 ms |

18 笔都到达与文档代际对应的 presented generation。短笔的回调仍有偶发长尾，例如 DPR2 粉笔最大 41.8 ms，DPR4 蜡笔最大 35.3 ms。这个轻场景中圆笔回调的 p95 最高。下面的原生对照单独回答大画布上持续写一笔时，缩小预览工作区能省多少工作。

## 在相同的最终输出上比较两种预览路径

主线为每个活动材质笔迹保留已稳定部分的覆盖率（coverage），再与可替换的笔尾合成。当整张 N32 平面超过 16 MiB，或单条目／共享预算不足时，就走临时瓦片路径。在大画布上，该路径把整条笔迹的各段重新串起来，在与笔迹范围相交的瓦片上重放。1000 × 650 CSS 像素在 DPR2、DPR4 下，单张平面分别约 9.9、39.7 MiB。[缓存准入和重放逻辑](../../../../runtime/render/src/material_preview_cache.cpp)

实验固定 4000 × 2600 像素的最终输出、笔宽 32、seed 42 和连续 160 个确认输入。A 使用主线全屏预览。B 使用同一渲染器和一张与设备网格对齐的 1792 × 1024 局部 surface，复用已稳定段，每次更新都清空全尺寸输出、贴回局部图像，并等待一次 GPU 完成。B 的范围预先涵盖整条测试轨迹。两种顺序 A→B、B→A 各测一次。计时包括预览更新、绘制、合成与同步，排除输入采集、落笔提交和像素读回。每次输入渲染一帧，各次运行以 160 帧的第 152 个有序值计 p95。[实验源码](metal_probe.cpp)

| 保留原始接头的对照 | 全屏 p95，两次运行 | 局部 p95，两次运行 | 累计送入绘制的 knot 数，全屏 → 局部 |
|---|---:|---:|---:|
| 粉笔 | 13.23 / 16.08 ms | 3.72 / 3.58 ms | 4,042 → 2,793 |
| 蜡笔 | 35.84 / 36.49 ms | 8.69 / 8.40 ms | 12,369 → 9,013 |

**蜡笔的纹理需要保留笔段接头。** 第一版直接复用局部预览，蜡笔在第 40 次输入时逐通道误差最多为 1。第 96 次输入时有 536 个像素超出 2/255，第 160 次有 2,359 个，最大误差 53/255。大画布的原始重放会保留相邻笔段的重合端点，形成一个长度为零的着色段。实验在局部预览中补回这个段，保留世界坐标、距离和 seed。在第 40、96、160 帧的全画布 RGBA 对照中，两个笔刷和两种运行顺序的最大误差均为 1/255。这项改动只作用于实验的预览副本。[初版数据](metal.json) · [接头修正后的逐帧数据](metal-joins.json)

局部路线为已稳定覆盖率及临时合成各用 7 MiB，局部输出另用 7 MiB，此外两边均有相同的全尺寸最终输出。本例中主线临时瓦片计数为 492,544 字节。三张局部 surface 合计 21 MiB 是按尺寸算出的像素存储；驱动实际显存还包含对齐、分配及在途资源。必须在笔迹越过局部范围、多指、多笔交叠或缩放时验证工作量、峰值和边界像素。

## 选择与静态分层

当前 Web 默认粉笔、蜡笔保存中心线、压力、配置和 seed，分别使用 compact 算法 6 和 5。仓库也有按 dab 保存的旧笔型，其渲染成本要另测。点选材质笔迹时，Runtime 对命中候选的点击位置做局部 alpha 采样，包含擦除掩码。框选／套索的精确几何目前覆盖部分笔型；遇到不支持的材质时可返回部分结果。活动书写不需要逐帧执行点选，局部 surface 实验保留了相同笔迹数据。用户在 Vibe 上观察到的交互可以单独作为产品取舍。[点选路径](../../../../runtime/interaction/src/canvas_region_selection.cpp) · [框选几何覆盖](../../../../runtime/render/src/selection_region_geometry.cpp)

对于正在写的一笔，下一步适合在 Render 的现有预览缓存中试做可按需增长的局部瓦片，复用稳定覆盖率，在材质着色前重画预测尾部。缓存要绑定 session、表面代际、相机、DPR、配置和 seed，按现有预算管理 GPU 资源，并通过原有可见性回执交接。对照场景应增加跨瓦片、半透明交叉、混合笔型、擦除／撤销、缩放、resize 和 context loss，以及 Web 上实际预览更新间隔和抬笔到稳定的耗时。

对于已经提交的历史，Render 已有按对象缓存和导航瓦片。若实测静态重放昂贵，可在同一 tile 内按原绘制顺序缓存连续的静态对象区段，选择、移动或擦除时只拆分和重建受影响部分。把所有同类材质画到固定最上层会改变“粉笔 → 圆笔 → 粉笔”的遮挡。该静态方案的收益尚待独立的重叠、编辑与平移对照。文档及历史仍由 OperationEngine 维护。[已实现的对象缓存](../../../../docs/planning/G5_RENDER_CACHE_RESULTS.md) · [导航瓦片](../../../../docs/planning/G5_WORLD_NAVIGATION_RESULTS.md)

## G5 工作包核对

现行 v0.3 执行计划含 22 项。下表按依赖归并可查实的实现或历史验证；各行的覆盖程度仍需正式 Gate 报告判定。当前仓库的 Gate 决策登记没有 G5 PASS。[现行 Notion 计划](https://app.notion.com/p/3f64c57a590c816e8e8ae42f396a3ff2) · [Gate 登记](../../../../.aegis/gates.json)

| 工作包 | 已看到的结果 | 待闭合 |
|---|---|---|
| 00–01　前置资格、工作负载和基础局部性 | 1K／10K 平面场景具备局部编辑证据。 | 绑定 FC-12 确定性混合场景、对应的 FC-13／原始真机资格及精确版本，复核层级和依赖恢复。[局部性结果](../../../../docs/planning/G5_SCENE_LOCALITY_RESULTS.md) |
| 02–07　空间索引与通用几何分块 | 有线性参照、均匀网格和分块查询证据，稀疏样本的长笔迹查询可跳过大部分 chunk。 | 对稀疏哈希、动态 R-tree、松散四叉树完成同负载的候选比较、100K／1M 扫描与默认选择；泛型分块及回退仍要做差分验证。[共享 Scene 验证](../g5-shared-scene/README.md) |
| 08–11　损伤、依赖、RenderGroup 与栅格缓存 | 局部变更、仅变换复用、按对象缓存及 Direct 回退已有实现。 | 补齐含效果、裁剪、重叠、资源变化的混合场景等价性。[Render cache 结果](../../../../docs/planning/G5_RENDER_CACHE_RESULTS.md) |
| 12–16　瓦片有效性、接缝、淘汰与画面交接 | 局部瓦片复用及导航后恢复已有测量；一次普通窗口中 DPR4 滚轮／触控恢复约 393／419 ms。 | DPR4 独立像素比对及受同步读回扰动的光学验证仍有缺口。[稳定恢复记录](../../../../docs/planning/G5_POST_NAVIGATION_SETTLE_20261117.md) |
| 17–19　调度、背压与资源预算 | 擦后立即导航的历史四例最长提交空窗 43.8–61.7 ms，活动擦除回调 p95 降到 7.8／7.2 ms。 | 稳定后平移曾有一次 5,125.1 ms 的收敛长尾；后续四种诊断为 428–545 ms，根因未定。11 月 29 日主线的擦除掩码复用提交没有为该场景补齐配对数据。[擦除审查](../../../../.aegis/results/G5-erase-feedback-frame-control-r1/review.md) · [恢复复核](../../../../.aegis/results/G5-settled-navigation-recovery-r1/README.md) |
| 20–21　Performance Playground、历史增长与 Gate 报告 | 公开 SDK 有 10K 对象、单笔 100K 点和多笔合计 1M 点的有界记录。 | 100K 平面对象快照在现行 repeated-field 接纳边界被拒；1M 对象工程样本遇到内存限制。需完成确定性 100K 混合对象、历史成本曲线、差分与平台报告。1M 对象用于工程选型。[规模验证](../g5-complex-scale/README.md) · [接纳边界](../../../../docs/planning/G5_LARGE_DOCUMENT_ADMISSION_REVIEW_2026_11_07.md) |

## 复现 Metal 对照

在相同基线的 macOS Release Ninja 构建上运行，使用仓库锁定的 Skia Metal SDK、Semantic SDK 和 core 依赖。构建需要启用测试和 headless Skia，能生成现有 `axiom_canonical_prepared_body_tests` 的 Ninja 规则。以下命令从仓库根执行。`AXIOM_METAL_BUILD` 指向该构建目录，采样期间应错开其他基准和编译。

```sh
review=verification/evidence/performance/g5-material-surface-review
probe_out=out/g5-material-surface-review
python3 "$review/build_metal.py" "$AXIOM_METAL_BUILD" "$probe_out"
"$probe_out/probe" "$probe_out/metal.json"
"$probe_out/probe" "$probe_out/metal-joins.json" --direct-joins
```
