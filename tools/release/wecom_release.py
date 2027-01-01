"""Build and send WeCom announcements for verified Axiom publications."""

import hashlib
import http.client
import json
import os
from pathlib import Path
import re
import subprocess
import sys
import tarfile
import tempfile
import unicodedata
from urllib.parse import urlencode

from tools.release.npm_publish import PACKAGE_NAME, PREVIEW_VERSION, REGISTRY, WEB_PREVIEW_TAG
from tools.release.version_identity import SEMVER, ci_build_number, validate_manifest


REPO = "Mostorm-Labs/axiom"
REPO_URL = f"https://github.com/{REPO}"
SHA = r"[0-9a-f]{40}"
MAX_CHANGES = 20
MAX_MARKDOWN_BYTES = 4096
WEB_ASSET = "axiom-sdk-js.zip"


def exact_revision(value):
    if not isinstance(value, str) or not re.fullmatch(SHA, value):
        raise ValueError("Expected an exact source revision")
    return value


def read_npm_identity(archive, version):
    preview = re.fullmatch(PREVIEW_VERSION, version)
    with tarfile.open(archive, "r:gz") as contents:
        metadata = {}
        for filename in ("package.json", "manifest.json"):
            entry = contents.getmember(f"package/{filename}")
            if not entry.isfile() or entry.size > 1024**2:
                raise ValueError("Invalid published Web SDK metadata member")
            with contents.extractfile(entry) as stream:
                metadata[filename] = stream.read()

    package = json.loads(metadata["package.json"])
    manifest = json.loads(metadata["manifest.json"])
    sdk = validate_manifest(manifest)
    revision = exact_revision(manifest.get("source_revision"))
    if (
        package.get("name") != PACKAGE_NAME
        or package.get("version") != version
        or type(package.get("buildNumber")) is not int
        or package["buildNumber"] != sdk["buildNumber"]
        or manifest.get("format") != "axiom-sdk-preview-v1"
        or manifest.get("kind") != "js-sdk"
        or manifest.get("files", {}).get("package.json") != hashlib.sha256(metadata["package.json"]).hexdigest()
    ):
        raise ValueError("Published Web SDK package and manifest identity differ")
    if preview:
        preview_metadata = manifest.get("npm_preview", {})
        if (
            ".".join(preview.groups()[:3]) != sdk["version"]
            or preview_metadata.get("name") != PACKAGE_NAME
            or preview_metadata.get("version") != version
            or preview_metadata.get("tag") != WEB_PREVIEW_TAG
            or preview_metadata.get("run_id") != preview[4]
            or preview_metadata.get("run_attempt") != preview[5]
        ):
            raise ValueError("Published Web preview provenance does not match its version")
    elif sdk["version"] != version:
        raise ValueError("Published stable Web package version differs from its manifest")
    return {"version": version, "revision": revision, "buildNumber": sdk["buildNumber"]}


def capture_npm_baseline(*, stable_only=False):
    # npm uses the existing publication step's scoped credentials and validates
    # the downloaded tarball against the registry's integrity metadata.
    def npm(*args):
        return subprocess.check_output(
            ["npm", *args, f"--registry={REGISTRY}", "--prefer-online"], stderr=subprocess.PIPE
        )

    try:
        try:
            result = npm("view", PACKAGE_NAME, "dist-tags", "--json")
        except subprocess.CalledProcessError as error:
            # The publisher already authenticated. A structured package 404 can
            # occur on the first publication; failures for an existing tag stay fatal.
            try:
                details = json.loads(error.output or "{}")
            except json.JSONDecodeError:
                raise error from None
            if details.get("error", {}).get("code") != "E404":
                raise
            return None
        tags = json.loads(result or "{}")
        if not isinstance(tags, dict):
            raise ValueError("Expected npm dist-tag metadata")
        tag = WEB_PREVIEW_TAG if not stable_only and WEB_PREVIEW_TAG in tags else "latest"
        if tag not in tags:
            return None
        version = tags[tag]
        pattern = PREVIEW_VERSION if tag == WEB_PREVIEW_TAG else SEMVER
        if not isinstance(version, str) or not re.fullmatch(pattern, version):
            raise ValueError("Unexpected npm baseline version for the selected channel")
        with tempfile.TemporaryDirectory() as directory:
            npm("pack", f"{PACKAGE_NAME}@{version}", "--ignore-scripts", "--pack-destination", directory)
            published = read_npm_identity(Path(directory) / f"mostorm-axiom-{version}.tgz", version)
            return {"version": published["version"], "revision": published["revision"]}
    except (subprocess.CalledProcessError, tarfile.TarError, KeyError):
        raise ValueError("Could not verify the previous published npm Web SDK") from None


def gh_json(*args):
    return json.loads(subprocess.check_output(["gh", *args]))


def git(*args):
    return subprocess.check_output(["git", *args], text=True).strip("\n")


def tag_revision(tag):
    return exact_revision(git("rev-parse", "--verify", f"refs/tags/{tag}^{{commit}}"))


def stable_version(release):
    match = re.fullmatch(rf"v({SEMVER})", release.get("tag_name", ""))
    if not match or release.get("draft") is not False or release.get("prerelease") is not False:
        return None
    if not release.get("published_at"):
        return None
    version = match[1]
    name = re.fullmatch(rf"Axiom SDK ({re.escape(version)}(?:\.[1-9][0-9]*)?)", release.get("name", ""))
    return name[1] if name else None


def previous_stable(pages, cutoff, *, web=False):
    candidates = (
        release for page in pages for release in page
        if stable_version(release)
        and (release["published_at"], release["id"]) < cutoff
        and (not web or any(asset["name"] == WEB_ASSET and asset["state"] == "uploaded"
                            for asset in release.get("assets", [])))
    )
    return max(candidates, key=lambda release: (release["published_at"], release["id"]), default=None)


def github_history():
    return gh_json("api", "--paginate", "--slurp", f"repos/{REPO}/releases?per_page=100")


def github_release_manifest(tag, revision):
    manifest = gh_json("release", "download", tag, "--repo", REPO, "--pattern", "release.json", "--output", "-")
    sdk = validate_manifest(manifest)
    if (
        manifest.get("format") != "axiom-consumer-release-v1"
        or exact_revision(manifest.get("source_revision")) != revision
        or f"v{sdk['version']}" != tag
        or not re.fullmatch(r"[0-9a-f]{64}", manifest.get("assets", {}).get(WEB_ASSET, ""))
    ):
        raise ValueError("GitHub release manifest does not match its tag, revision and SDK asset")
    return {"version": sdk["displayVersion"], "revision": manifest["source_revision"],
            "buildNumber": sdk["buildNumber"]}


def full_release(env, revision):
    tag = env.get("GITHUB_REF_NAME", "")
    if not re.fullmatch(rf"v{SEMVER}", tag) or tag_revision(tag) != revision:
        raise ValueError("GitHub release tag does not resolve to the build revision")
    current = gh_json("api", f"repos/{REPO}/releases/tags/{tag}")
    url = f"{REPO_URL}/releases/tag/{tag}"
    display_version = stable_version(current)
    if current.get("tag_name") != tag or not display_version or current.get("html_url") != url:
        raise ValueError("GitHub release does not match the published Axiom release for this build")
    published = github_release_manifest(tag, revision)
    if published["buildNumber"] != ci_build_number(env) or published["version"] != display_version:
        raise ValueError("GitHub release manifest does not match the published Axiom release for this build")
    previous = previous_stable(github_history(), (current["published_at"], current["id"]))
    baseline = {"version": stable_version(previous), "revision": tag_revision(previous["tag_name"])} if previous else None
    return published, url, baseline


def preview_identity(archive, env):
    published = read_npm_identity(archive, env.get("VERSION", ""))
    verify_preview_identity(published, env, exact_revision(env.get("GITHUB_SHA")))
    return published


def verify_preview_identity(published, env, revision):
    match = re.fullmatch(PREVIEW_VERSION, published.get("version", ""))
    if (
        not match or match[4] != env.get("GITHUB_RUN_ID") or match[5] != "1"
        or exact_revision(published.get("revision")) != revision
        or type(published.get("buildNumber")) is not int
        or published["buildNumber"] != ci_build_number(env)
    ):
        raise ValueError("Web preview metadata does not match the successful publication run")


def web_preview(env, revision):
    published = json.loads(env.get("WEB_IDENTITY", ""))
    verify_preview_identity(published, env, revision)
    baseline = json.loads(env.get("WEB_BASELINE", ""))
    if baseline is not None:
        if not isinstance(baseline, dict) or not re.fullmatch(rf"(?:{PREVIEW_VERSION}|{SEMVER})", baseline.get("version", "")):
            raise ValueError("Invalid Web preview baseline version")
        exact_revision(baseline.get("revision"))
    else:
        # Consult the stable GitHub Web SDK when the registry had no channel
        # baseline. Limit history to releases published before the dispatch.
        run = gh_json("api", f"repos/{REPO}/actions/runs/{env['GITHUB_RUN_ID']}")
        previous = previous_stable(github_history(), (run["created_at"], 0), web=True)
        if previous:
            tag = previous["tag_name"]
            revision = tag_revision(tag)
            verified = github_release_manifest(tag, revision)
            baseline = {"version": stable_version(previous), "revision": verified["revision"]}
    return published, baseline


def commit_subjects(previous, revision):
    if previous == revision:
        return []
    # An older preview source may have disappeared from branch history.
    if subprocess.run(["git", "cat-file", "-e", f"{previous}^{{commit}}"], check=False).returncode:
        git("fetch", "--no-tags", "origin", previous)
    subjects = git("log", f"--max-count={MAX_CHANGES + 1}", "--format=%x01%s", f"{previous}..{revision}", "--")
    return [line[1:] for line in subjects.split("\n")] if subjects else []


def plain_subject(subject):
    # Use literal punctuation for the constructs interpreted by WeCom Markdown.
    punctuation = str.maketrans("\\`*_~[]()<>&@:#|!", "＼｀＊＿～［］（）＜＞＆＠：＃｜！")
    text = "".join(" " if unicodedata.category(char).startswith("C") else char for char in subject)
    text = " ".join(text.translate(punctuation).split()) or "无标题提交"
    return text if len(text) <= 180 else text[:179].rstrip() + "…"


def format_message(heading, links, baseline, revision, subjects):
    content = f"**{heading}**\n\n{links}"
    if baseline is None:
        return content + "\n\n**本次更新**\n未找到可验证的上次发布版本。"
    previous = baseline["revision"]
    content += (
        f"\n\n**本次更新（自 {baseline['version']}）**\n"
        f"[完整变更对比]({REPO_URL}/compare/{previous}...{revision})"
    )
    if not subjects:
        return content + ("\n- 两次发布使用相同源码。" if previous == revision else "\n- 当前源码范围内没有新增提交。")
    footer = "\n- 其余变更见完整对比。"
    for index, subject in enumerate(subjects):
        line = f"\n- {plain_subject(subject)}"
        if index == MAX_CHANGES or len((content + line + footer).encode("utf-8")) > MAX_MARKDOWN_BYTES:
            return content + footer
        content += line
    return content


def release_message(env):
    revision = exact_revision(env.get("GITHUB_SHA"))
    run_id = env.get("GITHUB_RUN_ID", "")
    if not re.fullmatch(r"[1-9][0-9]*", run_id):
        raise ValueError("Expected a positive GitHub Actions run ID")
    run_link = f"[发布记录]({REPO_URL}/actions/runs/{run_id})"
    channel = env.get("CHANNEL")
    if channel == "full":
        published, url, baseline = full_release(env, revision)
        heading = f"Axiom SDK {published['version']} 正式发布"
        links = f"[GitHub 发布页]({url}) · {run_link}"
    elif channel == "web":
        published, baseline = web_preview(env, revision)
        version = published["version"]
        heading = f"Axiom Web SDK {version} 预览版已发布到 npm"
        links = f"`{PACKAGE_NAME}@{version}` · {run_link}"
    else:
        raise ValueError("Expected a full or Web preview publication")
    revision = published["revision"]
    links += f"\n构建号 {published['buildNumber']} · 源码 [{revision[:12]}]({REPO_URL}/commit/{revision})"
    subjects = commit_subjects(baseline["revision"], revision) if baseline else []
    return format_message(heading, links, baseline, revision, subjects)


def formal_message(identity, scope):
    """Wrap the original candidate text, without consulting release history."""
    from tools.ci import changelist
    revision, version, build, run = (identity[k] for k in ('sha', 'version', 'build', 'run'))
    if scope == 'web':
        title = f'Axiom Web SDK {version} 正式发布（仅 Web）'
        link = f'`npm install @mostorm/axiom@{version} --registry=https://npm.nearhub.cc/`'
    elif scope == 'full':
        title = f'Axiom SDK {version}.{build} 正式发布'
        link = f'[GitHub 发布页]({REPO_URL}/releases/tag/v{version})'
    else:
        raise ValueError('Invalid formal notification scope')
    message = (f'**{title}**\n\n{link} · [发布记录]({REPO_URL}/actions/runs/{run})\n'
               f'构建号 {build} · 源码 [{revision[:12]}]({REPO_URL}/commit/{revision})')
    if 'changelist' in identity:
        message += '\n\n' + changelist.checked(identity['changelist'], scope)
    if len(message.encode('utf-8')) > MAX_MARKDOWN_BYTES:
        raise ValueError('WeCom Markdown exceeds the byte limit')
    return message


class WeComRejected(ValueError):
    """The webhook explicitly rejected the request without accepting a message."""


def send_message(key, content):
    if not key:
        raise ValueError("Missing WECOM_ROBOTS_KEY repository secret")
    if not re.fullmatch(r"[A-Za-z0-9_-]+", key):
        raise ValueError("WECOM_ROBOTS_KEY must contain only the robot webhook key")

    path = "/cgi-bin/webhook/send?" + urlencode({"key": key})
    body = json.dumps({"msgtype": "markdown", "markdown": {"content": content}}, ensure_ascii=False)
    # A direct HTTPS request does not follow redirects. Never log the URL or response body.
    connection = http.client.HTTPSConnection("qyapi.weixin.qq.com", timeout=20)
    try:
        connection.request("POST", path, body.encode("utf-8"), {"Content-Type": "application/json; charset=utf-8"})
        with connection.getresponse() as response:
            if response.status != 200:
                raise ValueError("WeCom webhook did not return HTTP 200")
            reply = json.load(response)
    except (OSError, http.client.HTTPException, UnicodeError, json.JSONDecodeError):
        raise ValueError("WeCom webhook request or response failed") from None
    finally:
        connection.close()

    error_code = reply.get("errcode") if isinstance(reply, dict) else None
    if type(error_code) is not int:
        raise ValueError("WeCom webhook response has no integer errcode")
    if error_code != 0:
        raise WeComRejected(f"WeCom rejected the release notification with errcode {error_code}")


def main(args, env):
    try:
        if args == ["capture-npm-baseline"]:
            print(json.dumps(capture_npm_baseline(), separators=(",", ":")))
        elif len(args) == 2 and args[0] == "preview-identity":
            print(json.dumps(preview_identity(args[1], env), separators=(",", ":")))
        elif args == ["render"]:
            print(release_message(env))
        elif len(args) == 2 and args[0] == "send":
            message = Path(args[1]).read_text(encoding="utf-8").rstrip("\n")
            if not message or len(message.encode("utf-8")) > MAX_MARKDOWN_BYTES:
                raise ValueError("Invalid WeCom Markdown message size")
            send_message(env.get("WECOM_ROBOTS_KEY", "").strip(), message)
            print("WeCom accepted the SDK publication notification.")
        else:
            raise ValueError("Expected capture-npm-baseline, preview-identity <archive>, render or send <message-file>")
    except (OSError, ValueError, subprocess.CalledProcessError) as error:
        print(f"WeCom notification failed. {error}", file=sys.stderr)
        return 1
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:], os.environ))
