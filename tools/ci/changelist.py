"""Trusted, data-only SDK release note format. Also loaded from the base planner archive."""
from dataclasses import dataclass
import os
import re
import subprocess
import unicodedata

GROUPS = ("新增", "优化", "修复", "升级说明")
MAX_BYTES = 3072  # leave room for channel-specific links and provenance
VERSION = r"(?:0|[1-9][0-9]*)(?:\.(?:0|[1-9][0-9]*)){2}"
SHA = r"[0-9a-f]{40}"
HEADER = re.compile(rf"<!-- axiom-changelist-v1 (full|web) ({VERSION}) ({VERSION})@({SHA}) ({SHA}) -->")
OTHER_PLATFORMS = re.compile(r"android|ios\b|ipad|windows|macos|react[ -]?native|\brnw?\b|原生|全端", re.I)
NOISE = re.compile(r"^(?:Web[ ：:]+)?(?:ci\b|测试[：: ]|单测|流水线|版本同步|同步版本|更新版本号|bump\b|merge\b)", re.I)
# Keep identifiers such as SDK_VERSION readable. No Markdown links, mentions,
# tags, code, escapes, checkboxes, embedded headings or hidden controls.
UNSAFE = re.compile(r"[\\`*~\[\]<>@#&|]|(?:^|\W)_|_(?:$|\W)|https?://", re.I)


def path(version):
    if not re.fullmatch(VERSION, version):
        raise ValueError("需要三段 SDK 版本号")
    return f"docs/release-notes/{version}.md"


def render(draft, scope):
    """Normalize an operator's Chinese draft. Never publish raw commit subjects."""
    if scope not in ("full", "web") or not isinstance(draft, str):
        raise ValueError("无效的发布范围或正文")
    groups = {name: [] for name in GROUPS}
    seen = set()
    group = None
    for raw in draft.replace("\r\n", "\n").split("\n"):
        if any(unicodedata.category(c)[0] == "C" or c in "\u2028\u2029" for c in raw):
            raise ValueError("更新说明含不可见字符")
        line = raw.strip()
        if not line or line == "-":
            continue
        if line.startswith("## ") or (line.startswith("**") and line.endswith("**")):
            group = line[3:] if line.startswith("## ") else line[2:-2]
            if group not in groups:
                raise ValueError("未知更新说明分组")
            continue
        if group is None or not line.startswith("- "):
            raise ValueError("请在分组下逐行使用 - 列出变化")
        item = " ".join(line[2:].split())
        key = item.casefold().rstrip("。.")
        if key in seen or NOISE.match(item):
            continue
        seen.add(key)
        groups[group].append("- " + item)
    body = "\n\n".join(f"**{name}**\n" + "\n".join(items) for name, items in groups.items() if items)
    return checked(body, scope)


def checked(body, scope):
    """Validate a frozen body without editing, sorting or rendering it again."""
    if scope not in ("full", "web") or not isinstance(body, str) or not body or len(body.encode()) > MAX_BYTES:
        raise ValueError(f"更新正文不能为空或超过 {MAX_BYTES} 个 UTF-8 字节，请合并同类项")
    seen = set()
    remaining = [f"**{name}**" for name in GROUPS]
    for block in body.split("\n\n"):
        title, *items = block.split("\n")
        if title not in remaining or not items:
            raise ValueError("更新说明分组为空、重复或顺序不正确")
        remaining = remaining[remaining.index(title)+1:]
        for line in items:
            item = line.removeprefix("- ")
            key = item.casefold().rstrip("。.")
            if (line != "- " + " ".join(item.split()) or key in seen or NOISE.match(item)
                    or not re.search(r"[\u3400-\u9fff]", item) or UNSAFE.search(item)
                    or any(unicodedata.category(c)[0] == "C" for c in item)):
                raise ValueError("请使用不重复的中文纯文本，移除无关项、链接、提及和控制字符")
            if scope == "web" and (not item.startswith("Web") or OTHER_PLATFORMS.search(item)):
                raise ValueError("Web 单发的每项须以 Web 开头，且只能描述 Web 变化")
            seen.add(key)
    return body


@dataclass(frozen=True)
class Notes:
    scope: str
    version: str
    baseline: str
    base: str
    source: str
    body: str

    def encode(self):
        header = f"<!-- axiom-changelist-v1 {self.scope} {self.version} {self.baseline}@{self.base} {self.source} -->"
        if not HEADER.fullmatch(header) or tuple(map(int, self.baseline.split("."))) >= tuple(map(int, self.version.split("."))):
            raise ValueError("更新说明的版本或来源无效")
        data = (header + "\n\n" + checked(self.body, self.scope) + "\n").encode("utf-8")
        if len(data) > 4096:
            raise ValueError("更新说明文件过长")
        return data


def parse(data, version, scope=None):
    if not isinstance(data, bytes) or len(data) > 4096:
        raise ValueError("无效的更新说明文件")
    header, _, body = data.decode("utf-8").partition("\n\n")
    match = HEADER.fullmatch(header)
    if not match or match[2] != version or (scope and match[1] != scope):
        raise ValueError("更新说明与发布范围或版本不符")
    notes = Notes(*match.groups(), body.removesuffix("\n"))
    if notes.encode() != data:
        raise ValueError("更新说明需要规范的 UTF-8、LF 换行和末尾换行")
    return notes


def git(*args):
    return subprocess.check_output(["git", "--no-replace-objects", *args], env={"PATH": os.environ["PATH"]})


def ancestor(base, tip):
    if not all(re.fullmatch(SHA, value) for value in (base, tip)):
        raise ValueError("需要确切的 Git 提交")
    git("merge-base", "--is-ancestor", base, tip)


def at(sha, version, scope=None, *, historical=False):
    """Read the immutable tree, including in a later main checkout. Never follow symlinks."""
    if not re.fullmatch(SHA, sha):
        raise ValueError("需要确切的源码提交")
    name = path(version)
    entry = git("ls-tree", "-zl", sha, "--", name)
    if not entry and historical and not git("ls-tree", sha, "--", "tools/ci/changelist.py"):
        return None
    if not entry.startswith(b"100644 blob ") or int(entry.split(b"\t")[0].split()[-1]) > 4096:
        raise ValueError("缺失或无效的更新说明 " + name)
    return parse(git("show", sha + ":" + name), version, scope)
