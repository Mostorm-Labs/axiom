# 历史资料与离线恢复

日常开发先查 [SDK](../../sdk/)、[Demo](../../demos/README.md) 和 [WPF 调试应用](../../apps/README.md)。
架构依据以 [Notion 镜像清单](../notion/manifest.yaml) 为准。旧记录保留原提交、失败结论和验收范围。

## 归档范围

[原始路径清单](archive-405199703.txt) 对应 [提交 405199703](https://github.com/Mostorm-Labs/axiom/tree/405199703e4e0a8d544e17b0e26e7b65a1fd21d8)。
共 724 个文件，原始内容 21,019,723 字节。每个文件均与整理前的 Git 对象逐字节核对。

| 范围 | 文件数 | 保留在当前工作树的部分 |
| --- | ---: | --- |
| Aegis 的两组检查点和三组发布记录 | 33 | 冻结包仍引用的检查点和发布记录、权限和门禁状态、回放输入及测试快照 |
| POC-01 历史报告、G0 阶段计划和 CDP 采集脚本 | 35 | [POC 各端验证入口](../../verification/pocs/README.md)、G0 引导测试和原始金样 |
| 文字、图片、连线的阶段执行包 | 447 | [文字](../planning/fc02/README.md) 与 [连线](../planning/fc05/README.md) 收尾记录、消费者契约和独立审查依据 |
| FC-08 一次性执行工具 | 11 | [验证与物化工具](../../tools/fc08/)、H03 输入及测试、D/E 宿主构建和浏览器脚本 |
| SDK 0.x 发布记录、早期 RN 设备证据和交接说明 | 180 | [当前接口清单](../planning/sdk/evidence/20261213-sdk-inventory/README.md)、[Windows 联调说明](../planning/sdk/react-native/windows-remote-debug.md) 及其引用的 RNW 003 参考工程 |
| G5 阶段测量报告 | 18 | 运行器、冻结依据、在用样本和当前回归测试 |

历史记录中的路径相对于当时的源码树。POC-05 原报告中的 [Web 测试](../../verification/pocs/hybrid_surface/platform/web/tests/hybrid_surface.spec.mjs)
和 [Android 宿主](../../verification/pocs/hybrid_surface/platform/react_native/android/) 现随验证工程维护。
旧版 G5 方案仍引用两份早期记录。[DPR 说明](../../verification/evidence/performance/g5-live-dpr-drag/README.md)
和 [待审请求](https://github.com/Mostorm-Labs/axiom/blob/772a44ecb37d43438fe9678fc17cbd17d32dc99f/.aegis/results/G5-UR0b-candidate-r1/review-request.json) 按 `135bc2a7` 的原始字节保留。待审请求不代表验收通过。

## 离线导出

在包含该提交的仓库根目录运行。输出在已忽略的 `out/` 内，命令不会切换分支或覆盖工作树。
如需执行旧脚本，请先核对它绑定的提交、依赖版本及外部证据。历史运行包中引用的本机产物可能从未纳入 Git。

```sh
python3 - <<'PY'
from pathlib import Path
import hashlib
import subprocess
import zipfile

revision = "405199703e4e0a8d544e17b0e26e7b65a1fd21d8"
paths = Path("docs/history/archive-405199703.txt").read_text().splitlines()
output = Path("out/axiom-history-405199703.zip")
output.parent.mkdir(exist_ok=True)
subprocess.run(["git", "-c", "core.autocrlf=false", "archive", "--format=zip",
                "-o", output, revision, "--", *paths], check=True)
digest = hashlib.sha256()
with zipfile.ZipFile(output) as archive:
    for name in sorted(n for n in archive.namelist() if not n.endswith("/")):
        digest.update(name.encode() + b"\0" + hashlib.sha256(archive.read(name)).digest())
if digest.hexdigest() != "ce82e1ca5760296e611d6d4158b1b5038e27c61367aec7964704c7e18a703f22":
    raise SystemExit("Archive content mismatch")
print(output)
PY
```

更早的 Aegis、性能和 FC-08 样本归档见[验证证据索引](../../verification/evidence/README.md)。
