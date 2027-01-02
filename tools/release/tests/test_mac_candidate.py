"""Run the real candidate checkout and tool entry points in two offline Git trees."""
import hashlib
import json
import os
from pathlib import Path
import shutil
import subprocess
import sys
import tempfile
import textwrap
import unittest

ROOT = Path(__file__).resolve().parents[3]
WORKFLOW = (ROOT/'.github/workflows/rn-execute.yml').read_text()


def step(name):
    block = WORKFLOW.split('      - name: '+name+'\n', 1)[1].split('\n      - ', 1)[0]
    run = block.split('        run: ', 1)[1]
    return textwrap.dedent(run[2:]) if run.startswith('|\n') else run


class MacCandidate(unittest.TestCase):
    def exercise(self, *, split):
        with tempfile.TemporaryDirectory(prefix='Mac candidate ') as tmp:
            root = Path(tmp).resolve()
            control, product = root/'g42', root/'w42'
            env = dict(PATH=os.environ['PATH'], HOME=str(root), GIT_CONFIG_NOSYSTEM='1',
                       GIT_ALLOW_PROTOCOL='file', GIT_TERMINAL_PROMPT='0')

            def git(cwd, *args):
                return subprocess.check_output(['git', *args], cwd=cwd, env=env, text=True).strip()

            def commit():
                git(control, 'add', '.')
                git(control, '-c', 'user.name=fixture', '-c', 'user.email=fixture@example.invalid',
                    'commit', '-qm', 'fixture')
                return git(control, 'rev-parse', 'HEAD')

            routing = control/'.github/routing'
            routing.mkdir(parents=True)
            (control/'tools/release').mkdir(parents=True)
            (control/'sdk').mkdir()
            (control/'sdk/product').write_text('reviewed')
            (control/'deps.lock.json').write_text(json.dumps({'dependencies':{'node':{
                'version':'fixture','archives':{'darwin-arm64':{'extension':'tar.gz'}}}}}))
            # Stand-ins only for Xcode, locked dependencies and package installation.
            (control/'tools/bootstrap_deps.py').write_text(
                "import os,sys\nfrom pathlib import Path\n"
                "seed=Path(os.environ['RUNNER_TEMP'])/'Library/Caches/axiom-ci-public-v1'\n"
                "assert Path.home()!=seed.parents[2] and sys.argv[1:]==['--node','--mac-node-seed',str(seed)]\n"
                "n=Path('.deps/node/bin/node')\nn.parent.mkdir(parents=True)\n"
                "n.write_text('#!/bin/sh\\nexit 0\\n')\nn.chmod(0o755)\n")
            (routing/'locked-wheels.py').write_text('')
            (routing/'core.py').write_text("from pathlib import Path\nassert Path('sdk/product').read_text()=='reviewed'\n")
            git(control, 'init', '-q')
            git(control, 'config', 'uploadpack.allowFilter', 'true')
            git(control, 'config', 'uploadpack.allowAnySHA1InWant', 'true')
            descriptor = Path('schema/axiom/v1/descriptor/descriptor.lock.pb')
            manifest = Path('verification/corpus/semantic/v1/fixture-manifest.json')
            for name in (descriptor, manifest, Path('docs/authority')):
                (control/name).parent.mkdir(parents=True, exist_ok=True)
                (control/name).write_text('original')
            baseline = commit()
            (control/descriptor).write_text('current')
            if split:
                # A frozen candidate cannot take fixes via its own routing scripts.
                for script in ('mac-checkout.sh','mac-tools.sh','mac-identity.sh','apple-tools.sh'):
                    (routing/script).write_text('exit 97\n')
                source = commit()
                (control/'sdk/product').write_text('main has advanced')
            for script in ('mac-checkout.sh','mac-tools.sh','mac-identity.sh'):
                shutil.copyfile(ROOT/'.github/routing'/script, routing/script)
            shutil.copyfile(ROOT/'tools/release/apple_source.py', control/'tools/release/apple_source.py')
            (routing/'apple-tools.sh').write_text('developer=fixture\n')
            digest = hashlib.sha256(b'original').hexdigest()
            script = (ROOT/'.github/routing/mac-reference.sh').read_text().replace(
                'https://github.com/Mostorm-Labs/axiom.git', control.as_uri()).replace(
                'e7a0581706b4e4370fd397ccffef81aa84e48a27', baseline).replace(
                'ca3d93f126d32f22d4972e8c019f16e7e6b41068a69db9cd09f9dbf2d5547239', digest)
            (routing/'mac-reference.sh').write_text(script)
            controller = commit()
            if not split:
                source = controller
            git(root, 'init', '-q', str(product))
            git(product, 'remote', 'add', 'origin', control.as_uri())
            git(product, 'fetch', '-q', '--depth=1', '--filter=blob:none', 'origin', source)
            git(product, 'sparse-checkout', 'set', '--no-cone', '/.github/', '!/docs/', '!/verification/corpus/')
            git(product, 'checkout', '-q', '--detach', source)
            self.assertFalse((product/'sdk/product').exists())
            ref = 'refs/tags/v2.12.7-rc.3'
            prefix = 'Mostorm-Labs/axiom/.github/workflows/'
            proof = dict(run=42,attempt=1,sha=source,ref=ref,build=261)
            env.update(GITHUB_WORKSPACE=str(root), RUNNER_TEMP=str(root), GITHUB_ENV=str(root/'out'),
                       GITHUB_REPOSITORY='Mostorm-Labs/axiom', GITHUB_REPOSITORY_ID='1306396623',
                       GITHUB_SHA=source, GITHUB_WORKFLOW_SHA=source, GITHUB_REF=ref,
                       GITHUB_WORKFLOW_REF=prefix+'sdk-preview-release.yml@'+ref, GITHUB_REF_PROTECTED='true',
                       CONTROL_SHA=controller, CONTROL_REF=prefix+'rn-execute.yml@refs/heads/main',
                       GITHUB_EVENT_NAME='push', GITHUB_RUN_ID='42', GITHUB_RUN_NUMBER='261',
                       GITHUB_RUN_ATTEMPT='1', GITHUB_JOB='native', GITHUB_ACTOR_ID='55',
                       GITHUB_ACTOR='luckievan', GITHUB_TRIGGERING_ACTOR='luckievan',
                       RUNNER_NAME='mac-ci-arm64-03-Gin', RUNNER_ENVIRONMENT='self-hosted',
                       RUNNER_OS='macOS', RUNNER_ARCH='ARM64', AXIOM_MAIN_PYTHON=sys.executable,
                       AXIOM_BUILD_NUMBER='261', AXIOM_RELEASE_MAC_ID='666', AXIOM_MAC_SCOPE='03',
                       AXIOM_NATIVE_TREE=git(product, 'rev-parse', 'HEAD^{tree}'), PROOF=json.dumps(proof),
                       AXIOM_AUTO_APPLE='true', DELIVER='true', PORTABLE='true', AXIOM_RECIPIENT='age1'+'a'*58)

            def run(command, **changes):
                return subprocess.run(['/bin/bash','-e','-c',command], cwd=product, env=env | changes,
                                      capture_output=True, text=True, timeout=60)

            self.assertIn('sparse-checkout: |\n            tools\n            .github/routing', WORKFLOW)
            bind = step('Bind automatic Apple producer identity')
            result = run(bind)
            self.assertEqual(result.returncode,0,result.stderr)
            env.update(line.split('=',1) for line in (root/'out').read_text().splitlines())
            self.assertEqual(env['AXIOM_MAC_ROUTING'],str(routing))
            checkout = step('Expand trusted Mac checkout')
            tools = step('Compile unsigned native SDKs').splitlines()[0]
            self.assertIn('mac-tools.sh',tools)
            for command in (checkout, tools):
                for change in (dict(CONTROL_SHA='c'*40), dict(GITHUB_SHA='d'*40),
                               dict(AXIOM_NATIVE_TREE='e'*40), dict(AXIOM_ADMISSION_PROOF=json.dumps(proof | {'run':43})),
                               dict(CONTROL_REF=prefix+'rn-execute.yml@refs/heads/other'),dict(RUNNER_NAME='wrong'),
                               dict(AXIOM_AUTO_APPLE='false'),dict(GITHUB_REF_PROTECTED='false')):
                    with self.subTest(command=command,field=next(iter(change))):
                        self.assertNotEqual(run(command,**change).returncode,0)
                        self.assertFalse((root/'axiom-tools-42').exists())
                result = run(command)
                self.assertEqual(result.returncode,0,result.stderr)
                self.assertEqual(git(product, 'rev-parse','HEAD'),source)
                self.assertEqual((product/'sdk/product').read_text(),'reviewed')
            self.assertTrue((root/'axiom-tools-42/v/bin/python').exists())
            self.assertEqual(git(product, 'rev-parse', '--is-shallow-repository'), 'true')
            self.assertFalse((product/manifest).exists())
            (product/'sdk/product').write_text('staged')
            git(product, 'add', 'sdk/product')
            (product/'private').write_text('not for verification')
            # The secondary checkout must not use the producer's remote, index or files.
            git(product, 'remote', 'set-url', 'origin', (root/'unreachable').as_uri())
            reference = step('Isolate CI-03 candidate with full ancestry and verified local blobs')
            self.assertIn("steps.candidate_reference.outcome == 'skipped' &&", WORKFLOW)
            dest = root/'a42'
            for change in (dict(CONTROL_SHA='c'*40), dict(GITHUB_SHA='d'*40), dict(AXIOM_NATIVE_TREE='e'*40)):
                self.assertNotEqual(run(reference, **change).returncode, 0)
                self.assertFalse(dest.exists())
            (routing/'mac-reference.sh').write_text(script.replace(digest, '0'*64))
            self.assertNotEqual(run(reference).returncode, 0)
            self.assertTrue(dest.is_dir())
            (routing/'mac-reference.sh').write_text(script)
            self.assertNotEqual(run(reference).returncode, 0)  # No reuse of a partial checkout.
            shutil.rmtree(dest)
            result = run(reference)
            self.assertEqual(result.returncode, 0, result.stderr)
            self.assertEqual((product/'sdk/product').read_text(), 'staged')
            self.assertFalse((dest/'private').exists())
            self.assertFalse((dest/'.git/objects/info/alternates').exists())
            shutil.rmtree(product)
            shutil.rmtree(control)
            self.assertEqual(git(dest, 'rev-parse', 'HEAD'), source)
            self.assertEqual(git(dest, 'rev-parse', '--is-shallow-repository'), 'false')
            self.assertEqual(git(dest, 'status', '--porcelain'), '')
            self.assertEqual(git(dest, 'show', f'{baseline}:{descriptor}'), 'original')
            self.assertEqual((dest/descriptor).read_text(), 'current')
            self.assertEqual((dest/manifest).read_text(), 'original')
            self.assertEqual((dest/'docs/authority').read_text(), 'original')
            self.assertEqual((dest/'sdk/product').read_text(), 'reviewed')

    def test_same_commit(self):
        self.exercise(split=False)

    def test_older_product_with_new_controller(self):
        self.exercise(split=True)
