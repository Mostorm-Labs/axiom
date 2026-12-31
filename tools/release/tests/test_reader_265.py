"""Run all four entry points against isolated, different Git checkouts."""
import os
from pathlib import Path
import shutil
import subprocess
import sys
import tempfile
import unittest

from tools.release import reader_265 as bridge


class Reader265(unittest.TestCase):
    def test_only_the_reader_comes_from_main(self):
        with tempfile.TemporaryDirectory() as tmp:
            base = Path(tmp).resolve()
            control, product = base/'control', base/'original'
            env = dict(HOME=tmp, PATH=os.environ['PATH'], GIT_CONFIG_NOSYSTEM='1',
                       GITHUB_EVENT_NAME='workflow_dispatch', GITHUB_REF='refs/heads/main',
                       GITHUB_REF_PROTECTED='true', GITHUB_REPOSITORY_ID='1306396623')

            def commit(root):
                def git(*args):
                    return subprocess.check_output(['git', *args], env=env, cwd=root, text=True).strip()
                git('init', '-q')
                git('add', '.')
                git('-c', 'user.name=fixture', '-c', 'user.email=fixture@example.invalid', 'commit', '-qm', 'fixture')
                return git('rev-parse', 'HEAD')

            for root in (control, product):
                (root/'tools/release').mkdir(parents=True)
                (root/'tools/__init__.py').touch()
            fixture = """from tools.release.github_read import GitHubRead
from tools.release import github_read, marker
assert marker.value == 'product' and GitHubRead is github_read.GitHubRead
print('verified')
"""
            for entry in bridge.ENTRIES.values():
                target = control if entry == 'delivery_probe' else product
                (target/'tools/release'/f'{entry}.py').write_text(fixture)
            (product/'tools/release/github_read.py').write_text('raise AssertionError("old reader")')
            (product/'tools/release/marker.py').write_text("value='product'")
            (control/'tools/release/marker.py').write_text("raise AssertionError('wrong source')")
            src = commit(product)
            path = control/'tools/release/reader_265.py'
            path.write_text(Path(bridge.__file__).read_text().replace(bridge.SOURCE, src))
            client = path.with_name('github_read.py')
            shutil.copyfile(Path(bridge.__file__).with_name('github_read.py'), client)
            tip = commit(control)
            env.update(GITHUB_SHA=tip,GITHUB_WORKFLOW_SHA=tip)

            def run(**changes):
                return subprocess.run([sys.executable,'-I','-B',path], cwd=product, env=env | changes,
                                      capture_output=True, text=True)

            for job in bridge.ENTRIES:
                name = 'sdk-delivery-probe' if job == 'originals' else 'release-recovery'
                env.update(GITHUB_JOB=job,GITHUB_WORKFLOW_REF=
                           f'Mostorm-Labs/axiom/.github/workflows/{name}.yml@refs/heads/main')
                result = run()
                self.assertEqual(result.returncode,0,result.stderr)
                self.assertEqual(result.stdout.strip(),'verified')
                for patch in [dict(GITHUB_EVENT_NAME='push'),dict(GITHUB_REF_PROTECTED='false'),
                              dict(GITHUB_SHA=src,GITHUB_WORKFLOW_SHA=src),dict(GITHUB_WORKFLOW_SHA=src)]:
                    self.assertNotEqual(run(**patch).returncode,0)
            client.write_text('# modified')
            self.assertNotEqual(run().returncode,0)
