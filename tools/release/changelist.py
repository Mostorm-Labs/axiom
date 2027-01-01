"""Prepare reviewable SDK release notes locally. No publication or notification entry points."""
import argparse
import json
from pathlib import Path
import re
import shlex
import subprocess

from tools.ci import changelist as notes, version_scope
from tools.release import batch_manifest, mosapi, wecom_release


def baseline(scope):
    if scope == "web":
        published = wecom_release.capture_npm_baseline(stable_only=True)
        if not published:
            raise ValueError("找不到可核验的 Web 正式包 latest")
        return published["version"], published["revision"]
    releases = [r for page in wecom_release.github_history() for r in page if wecom_release.stable_version(r)]
    if not releases:
        raise ValueError("找不到已公开的全端正式版")
    latest = max(releases, key=lambda r: (r["published_at"], r["id"]))
    tag = latest["tag_name"]
    sha = wecom_release.tag_revision(tag)
    verified = wecom_release.github_release_manifest(tag, sha)
    if verified["version"] != wecom_release.stable_version(latest):
        raise ValueError("全端正式版的 Build 与清单不符")
    return tag[1:], sha


def revision(ref):
    return notes.git("rev-parse", "--verify", "--end-of-options", ref + "^{commit}").decode().strip()


def ancestor(base, tip):
    if not all(re.fullmatch(notes.SHA, value) for value in (base, tip)):
        raise ValueError("需要确切的 Git 提交")
    notes.git("merge-base", "--is-ancestor", base, tip)


def product_paths(base, tip, scope):
    """Narrow the review, never infer product behavior from commit subjects."""
    ancestor(base, tip)
    paths = notes.git("diff", "--name-only", "-z", "--no-renames", base, tip, "--").decode().split("\0")
    inputs = ("runtime/", "schema/", "assets/", "sdk/api/", "sdk/web/", "sdk/common/", "demos/web/")
    if scope == "full":
        inputs += ("sdk/", "demos/", "packages/")
    result = []
    for path in paths:
        if not path.startswith(inputs) or path in (version_scope.VERSION, version_scope.PLAN):
            continue
        if re.search(r"(^|[/_.-])(tests?|spec|fixtures?|benchmarks?|ci)([/_.-]|$)", path, re.I):
            continue
        if scope == "web" and re.search(r"android|ios/|windows|win32|metal|macos|apple|\.mm$", path, re.I):
            continue
        if path in version_scope.CANDIDATES:
            try:
                sdk, mcp = [tuple(json.loads(version_scope.blob(ref, name))["version"] for ref in (base, tip))
                            for name in (version_scope.VERSION, version_scope.MCP + "package.json")]
                if version_scope.render(path, version_scope.blob(base, path), sdk, mcp) == version_scope.blob(tip, path):
                    continue
            except (ValueError, KeyError, subprocess.CalledProcessError):
                pass  # New, deleted or structurally changed product file. Include for review.
        result.append(path)
    return result


def changes(base, tip, scope):
    paths = product_paths(base, tip, scope)
    if paths:
        print("核对以下源码差异后，再写有证据的用户变化。")
        print(shlex.join(["git", "--literal-pathspecs", "diff", "--no-ext-diff", "--no-textconv",
                          base, tip, "--", *paths]))
    else:
        print("未筛出产品文件，请人工复核完整差异，勿编造更新。")
    return paths


def prepare(version, scope, source, *, draft=None, base=None):
    target = Path(notes.path(version))
    sha = revision(source)
    ancestor(sha, revision("origin/main"))
    if target.exists() or target.is_symlink():
        if target.is_symlink() or not target.is_file():
            raise ValueError("目标说明不是普通文件")
        current = notes.parse(target.read_bytes(), version, scope)
        print("保留现有更新说明，请复核并补充后续产品变化。\n" + current.body)
        changes(current.source, sha, scope)
        if draft is not None:
            raise ValueError("不会覆盖已有说明，请在原文件审改")
        return
    previous, start = baseline(scope)
    ancestor(start, sha)
    print(f"{scope}  {previous}@{start} → {version}@{sha}")
    if draft is None:
        print("请 AI 阅读实际 diff、公开契约及相关验证，按 ## 新增、## 优化、## 修复、## 升级说明分组。"
              "每项用 - 开头，写明平台、使用效果和必要的兼容操作。去重，略去空组、CI、测试、版本同步和未证实的推断。")
        if scope == "web":
            print("每项以 Web 开头，只写 Web 可见变化，共享代码需另核 Web 调用路径。")
        changes(start, sha, scope)
        print("完整差异可用 git diff --no-ext-diff --no-textconv", start, sha)
        print(f"python3 -m tools.release.changelist prepare {version} --scope {scope} "
              f"--source {sha} --base {start} --draft /path/to/reviewed.md")
        return
    if (base, source) != (start, sha):
        raise ValueError("发布基线或源码已变，请重新准备并复核差异")
    body = notes.render(draft.read_bytes().decode("utf-8"), scope)
    data = notes.Notes(scope, version, previous, start, sha, body).encode()
    if target.parent.is_symlink() or target.parent.parent.is_symlink():
        raise ValueError("更新说明目录不能是符号链接")
    target.parent.mkdir(parents=True, exist_ok=True)
    with target.open("xb") as stream:
        stream.write(data)
    print("请随版本 PR 审核并提交", target)
    print(body)


def check_candidate(sha, version, scope, previous):
    # Existing tags, formal promotion and recovery never refresh a baseline.
    current = notes.at(sha, version, scope, historical=previous is not None)
    if not current:
        if notes.at(previous.sha, version, scope, historical=True):
            raise ValueError("不得移除上一候选的更新说明")
        return
    if (current.baseline, current.base) != baseline(scope):
        raise ValueError("正式版基线已变，请先重新核对更新说明")
    ancestor(current.base, current.source)
    print("本轮沿用已审说明，若有新增产品变化，请先补充并合入。\n" + current.body)
    changes(current.source, sha, scope)


def preview(note, sha, build, run):
    """Offline preview. Only the GitHub batch marker uses synthetic bytes."""
    if not re.fullmatch(notes.SHA, sha) or not 0 < build <= 9007199254740991 or run < 1:
        raise ValueError("无效的预览来源、Build 或 run")
    identity = dict(repository_id=1306396623, event="push", actor="preview", actor_id=1,
                    triggering_actor="preview", authorized=True, attempt=1, run=run, build=build,
                    sha=sha, main_contains_sha=True, tag_sha=sha, ref="refs/tags/v"+note.version+"-rc.1",
                    version=note.version, changelist=note.body)
    channels = {"企微": wecom_release.formal_message(identity, note.scope)}
    if note.scope == "full":
        channels["MosAPI"] = mosapi.descriptions("v"+note.version, note.body)[1]["content"]
        channels["GitHub Release"] = batch_manifest.release_body(identity, b"preview only")
    return channels


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    commands = parser.add_subparsers(dest="operation", required=True)
    prep = commands.add_parser("prepare", help="提取 AI 审阅范围或保存已核实的草稿")
    prep.add_argument("version")
    prep.add_argument("--scope", required=True, choices=("full", "web"))
    prep.add_argument("--source", default="origin/main")
    prep.add_argument("--base")
    prep.add_argument("--draft", type=Path)
    show = commands.add_parser("preview", help="本地预览，不上传、不通知")
    show.add_argument("version")
    show.add_argument("--file", type=Path)
    show.add_argument("--sha", required=True)
    show.add_argument("--build", required=True, type=int)
    show.add_argument("--run", required=True, type=int)
    args = parser.parse_args()
    try:
        if args.operation == "prepare":
            prepare(args.version, args.scope, args.source, draft=args.draft, base=args.base)
        else:
            path = args.file or Path(notes.path(args.version))
            note = notes.parse(path.read_bytes(), args.version)
            for name, content in preview(note, args.sha, args.build, args.run).items():
                print(f"## {name}（预览，批次标记为示意）\n\n{content}\n")
    except (ValueError, OSError, subprocess.CalledProcessError) as error:
        parser.error(str(error))


if __name__ == "__main__":
    main()
