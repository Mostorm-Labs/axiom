# 2.13.0 Build 266 更新说明预览

仅供评审。以下是从 [2.12.7 到 2.13.0 候选源码的差异](https://github.com/Mostorm-Labs/axiom/compare/v2.12.7...424cfb59ce9028d919c80b30f8e0610be3da2bc3) 和 [原构建记录](https://github.com/Mostorm-Labs/axiom/actions/runs/53076358642) 制作的离线示例。
三份内容由同一个预览工具输出。GitHub 隐藏标记使用示例摘要。此文档不参与发布，不回填已选定的候选或线上内容。

掌擦模式和兼容行为见 [Web SDK 使用说明](https://github.com/Mostorm-Labs/axiom/blob/424cfb59ce9028d919c80b30f8e0610be3da2bc3/sdk/web/README.md#L1446) 和 [原生接口约定](https://github.com/Mostorm-Labs/axiom/blob/424cfb59ce9028d919c80b30f8e0610be3da2bc3/sdk/native/host_contract.md#L342)。
图形资源清理见 [Android 修复](https://github.com/Mostorm-Labs/axiom/commit/46cce7ec3bbda560a522fcc160f3b8cce7d5447e)。
没有独立的优化项，因此省略该组。

## 企微

```text
**Axiom SDK 2.13.0.266 正式发布**

[GitHub 发布页](https://github.com/Mostorm-Labs/axiom/releases/tag/v2.13.0) · [发布记录](https://github.com/Mostorm-Labs/axiom/actions/runs/53076358642)
构建号 266 · 源码 [424cfb59ce90](https://github.com/Mostorm-Labs/axiom/commit/424cfb59ce9028d919c80b30f8e0610be3da2bc3)

**新增**
- Web 和原生 SDK 支持设置智能掌擦模式。书写时可以用手掌擦掉整笔，也可以只擦掉扫过的部分，无需切换画笔。

**修复**
- 修复了 Android 刷新图片或字体时，主画布与预览窗口可能误清对方图形资源的问题。

**升级说明**
- 启用智能掌擦后，默认跟随普通橡皮擦的模式。需要保留原有局部擦除行为时，请将 palmEraser.mode 设为 partial。设置从下次手掌接触画布时生效。
```

## MosAPI

```text
**新增**
- Web 和原生 SDK 支持设置智能掌擦模式。书写时可以用手掌擦掉整笔，也可以只擦掉扫过的部分，无需切换画笔。

**修复**
- 修复了 Android 刷新图片或字体时，主画布与预览窗口可能误清对方图形资源的问题。

**升级说明**
- 启用智能掌擦后，默认跟随普通橡皮擦的模式。需要保留原有局部擦除行为时，请将 palmEraser.mode 设为 partial。设置从下次手掌接触画布时生效。

https://github.com/Mostorm-Labs/axiom/releases/tag/v2.13.0
```

## GitHub Release

```text
**新增**
- Web 和原生 SDK 支持设置智能掌擦模式。书写时可以用手掌擦掉整笔，也可以只擦掉扫过的部分，无需切换画笔。

**修复**
- 修复了 Android 刷新图片或字体时，主画布与预览窗口可能误清对方图形资源的问题。

**升级说明**
- 启用智能掌擦后，默认跟随普通橡皮擦的模式。需要保留原有局部擦除行为时，请将 palmEraser.mode 设为 partial。设置从下次手掌接触画布时生效。

Axiom SDK 2.13.0.266

Source commit: `424cfb59ce9028d919c80b30f8e0610be3da2bc3`

[Verified workflow run](https://github.com/Mostorm-Labs/axiom/actions/runs/53076358642)

<!-- axiom-batch-sha256:aeb72d0f21c7cd334e923bc66ac2e5bb66a5ed1925b15297bc814a7aa35e94a9 -->
```
