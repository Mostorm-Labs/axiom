"""Run PR Web consumers on the Linux producer, with its exact installed ZIP."""
import hashlib
import json
import os
from pathlib import Path
import shutil
import sys

from tools.ci.target_checks import node_tests
from tools.ci.web_handoff import FONT, compact_export, restore_export
from tools.ci.test_mcp_sdk import install_headless
from tools.release.demo_package import stage_web_demo
from verification.sdk_js.test_server import running_server, verify_entry

SAMPLE = Path('verification/w6-project/fixtures/axis-web.axiom')
RACES = 'packages/axiom-mcp/test/managed-web-races.test.mjs'


def main():
    if sys.platform != 'linux' or os.environ['RUNNER_OS'] != 'Linux':
        raise ValueError('Expected hosted Linux')
    tasks = set(json.loads(os.environ['PR_TARGETS']))
    install_headless(Path('out/ci-assets/axiom-sdk-js.zip'))
    sdk = Path('packages/axiom-mcp/node_modules/@mostorm/axiom').resolve(strict=True)
    demo = Path('out/ci-web-demo')
    stage_web_demo(Path.cwd(), sdk, demo)
    verify_entry(demo, 'index.html', script=demo / 'serve.py')
    env = dict(os.environ, AXIOM_W6_WEB_SDK=str(sdk))
    if tasks.intersection({'web-races', 'project-roundtrip', 'managed-web', 'managed-session'}):
        node_tests(RACES, env=env)
        with open(os.environ['GITHUB_OUTPUT'], 'a') as result:
            print('races=success', file=result)
    if 'project-roundtrip' in tasks:
        chrome = shutil.which('google-chrome')
        if not chrome:
            raise ValueError('Missing Chrome')
        output = Path('out/browser.axiom').resolve()
        with running_server(demo) as url:
            node_tests('verification/w6-project/web-demo.test.mjs', env=dict(
                env, AXIOM_W6_DEMO_URL=url, AXIOM_W6_CHROME=chrome, AXIOM_W6_EXPORT=str(output),
                AXIOM_W6_PROJECT_SAMPLE=str(SAMPLE.resolve(strict=True))))
        if output.is_symlink() or not 20 < output.stat().st_size <= 64 * 1024 * 1024:
            raise ValueError('Invalid browser export')
        data = output.read_bytes()
        font = FONT.read_bytes()
        packet = compact_export(data, font)
        if restore_export(packet, font) != data:
            raise ValueError('Export round trip failed')
        with Path('out/browser.packet').open('xb') as f:
            f.write(packet)
        digest = hashlib.sha256(packet).hexdigest()
        print('Transfer bytes:', len(packet))
        print('Browser export bytes:', output.stat().st_size)
        with open(os.environ['GITHUB_OUTPUT'], 'a') as result:
            print('digest=' + digest, file=result)


if __name__ == '__main__':
    main()
