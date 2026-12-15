"""Announce a verified Axiom GitHub release to the configured WeCom robot."""

import http.client
import json
import os
from pathlib import Path
import re
import sys
from urllib.parse import urlencode

from tools.release.version_identity import ci_build_number, identity


REPO_URL = "https://github.com/Mostorm-Labs/axiom"


def release_message(release, env):
    tag = env.get("GITHUB_REF_NAME", "")
    version = tag.removeprefix("v")
    sdk = identity(version, ci_build_number(env))
    run_id = env.get("GITHUB_RUN_ID", "")
    if not re.fullmatch(r"[1-9][0-9]*", run_id):
        raise ValueError("Expected a positive GitHub Actions run ID")

    url = f"{REPO_URL}/releases/tag/v{version}"
    display_version = sdk["displayVersion"]
    if (
        tag != f"v{version}"
        or release.get("tagName") != tag
        or release.get("name") != f"Axiom SDK {display_version}"
        or release.get("url") != url
        or release.get("isDraft") is not False
        or release.get("isPrerelease") is not False
        or not release.get("publishedAt")
    ):
        raise ValueError("GitHub release does not match the published Axiom release for this build")

    return (
        f"**Axiom SDK {display_version} 已发布到 GitHub**\n\n"
        f"[GitHub 发布页]({url}) · "
        f"[npm 发布状态]({REPO_URL}/actions/runs/{run_id})"
    )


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
        raise ValueError(f"WeCom rejected the release notification with errcode {error_code}")


def main(release_file, env):
    try:
        content = release_message(json.loads(Path(release_file).read_text(encoding="utf-8")), env)
        send_message(env.get("WECOM_ROBOTS_KEY", "").strip(), content)
    except (OSError, ValueError) as error:
        print(f"WeCom notification failed. {error}", file=sys.stderr)
        return 1
    print("WeCom accepted the GitHub release notification.")
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv[1], os.environ))
