import io
import os
from pathlib import Path
import tempfile
import unittest
from unittest.mock import patch

from tools.release import stage_locked_assets as assets


def response(data, content_range=None):
    stream = io.BytesIO(data)
    stream.status = 206 if content_range else 200
    stream.headers = {'Content-Range': content_range}
    return stream


@patch.dict(os.environ, READ_TOKEN='test')
@patch.object(assets.time, 'sleep', lambda _: None)
class TransferTests(unittest.TestCase):
    def test_resume_or_restart(self):
        for last in [response(b'cd', 'bytes 2-3/4'), response(b'abcd')]:
            with tempfile.TemporaryDirectory() as folder, patch.object(
                assets.urllib.request, 'urlopen', side_effect=[response(b'ab'), last]
            ) as fetch:
                dest = Path(folder) / 'asset'
                assets.transfer(assets.API + 'assets/1', dest, 4)
                self.assertEqual(dest.read_bytes(), b'abcd')
                request = fetch.call_args.args[0]
                self.assertEqual(request.headers['Range'], 'bytes=2-')
                self.assertNotIn('Authorization', request.headers)

    def test_invalid_range_never_installs(self):
        with tempfile.TemporaryDirectory() as folder, patch.object(
            assets.urllib.request, 'urlopen',
            side_effect=[response(b'ab'), response(b'xx', 'bytes 1-2/4')]
        ):
            dest = Path(folder) / 'asset'
            with self.assertRaisesRegex(RuntimeError, 'range'):
                assets.transfer(assets.API + 'assets/1', dest, 4)
            self.assertFalse(dest.exists())


class LockedCacheTests(unittest.TestCase):
    def test_cold_warm_damaged_and_changed(self):
        from hashlib import sha256
        with tempfile.TemporaryDirectory() as directory:
            root = Path(directory)
            cache = root / 'cache'
            cache.mkdir()
            content = b'aaaa'

            def transfer(url, path, size):
                path.write_bytes(content)

            with patch.object(assets, 'release_assets', return_value=[
                    dict(id=1, size=4, name='archive')]), patch.object(
                    assets, 'transfer', side_effect=transfer) as fetch:
                def stage(job, data):
                    return assets.stage_one(root / job, 'tag', 'archive', sha256(data).hexdigest(), cache)

                first = stage('one', content)
                self.assertEqual(stage('two', content).read_bytes(), content)
                self.assertEqual(fetch.call_count, 1)
                first.write_bytes(b'xxxx')
                self.assertEqual(stage('one', content).read_bytes(), content)
                self.assertEqual(fetch.call_count, 1)
                next(cache.iterdir()).write_bytes(b'xxxx')
                self.assertEqual(stage('three', content).read_bytes(), content)
                self.assertEqual(fetch.call_count, 2)
                content = b'bbbb'
                self.assertEqual(stage('four', content).read_bytes(), content)
                self.assertEqual(fetch.call_count, 3)
                with self.assertRaisesRegex(ValueError, 'SHA256'):
                    stage('five', b'cccc')
                self.assertFalse((root / 'five/archive').exists())

    def test_pr_cannot_use_service_cache(self):
        with patch.object(assets.sys, 'platform', 'darwin'), patch.dict(
                os.environ, RUNNER_NAME='mac-ci-arm64-02', GITHUB_EVENT_NAME='pull_request',
                GITHUB_REPOSITORY='Mostorm-Labs/axiom', GITHUB_ACTOR='luckievan',
                GITHUB_TRIGGERING_ACTOR='luckievan'):
            self.assertIsNone(assets.trusted_cache())

    def test_ci03_requires_the_verified_native_assignment(self):
        context = dict(RUNNER_NAME='mac-ci-arm64-03-Gin', AXIOM_RELEASE_MAC_ID='666',
                       RUNNER_ENVIRONMENT='self-hosted', GITHUB_JOB='native',
                       GITHUB_REPOSITORY='Mostorm-Labs/axiom', GITHUB_EVENT_NAME='push',
                       GITHUB_ACTOR='luckievan', GITHUB_TRIGGERING_ACTOR='luckievan')
        with patch.object(assets.sys, 'platform', 'darwin'):
            for key, wrong in (('RUNNER_NAME', 'mac-ci-arm64-03'), ('AXIOM_RELEASE_MAC_ID', '490'),
                               ('RUNNER_ENVIRONMENT', 'github-hosted'), ('GITHUB_JOB', 'verify'),
                               ('GITHUB_EVENT_NAME', 'pull_request'), ('GITHUB_REPOSITORY', 'fork/axiom'),
                               ('GITHUB_ACTOR', 'other'), ('GITHUB_TRIGGERING_ACTOR', 'other')):
                with self.subTest(key=key), patch.dict(os.environ, context | {key: wrong}):
                    self.assertIsNone(assets.trusted_cache())

    @unittest.skipUnless(os.name == 'posix', 'Mac service home permissions')
    def test_ci03_locked_mirror_survives_only_as_verified_seeds(self):
        from hashlib import sha256
        import json
        import shutil
        from types import SimpleNamespace

        with tempfile.TemporaryDirectory() as directory:
            root = Path(directory)
            home, temp = root/'service', root/'job'
            home.mkdir()
            temp.mkdir()
            data = {'tool': b'host', 'runtime': b'arm64', 'skia': b'metal'}

            def digest(name):
                return sha256(data[name]).hexdigest()

            def item(name):
                return {'asset': name, 'sha256': digest(name)}

            data['index'] = json.dumps(dict(releaseSetId='set', hostTools={'macos-universal': item('tool')},
                                            runtimes={'macos-arm64': item('runtime')})).encode()
            (root/'semantic-sdk.lock.json').write_text(json.dumps(dict(
                releaseTag='sem', releaseSetId='set', indexAsset='index', indexSha256=digest('index'))))
            (root/'r1-full-skia-sdk.lock.json').write_text(json.dumps(dict(
                tag='gpu', targets={'metal': {'variants': {'release': item('skia')}}})))
            downloads = []

            def transfer(url, path, size):
                name = list(data)[int(url.rsplit('/', 1)[1]) - 1]
                downloads.append(name)
                path.write_bytes(data[name])

            with patch.object(assets, 'REPO', root), patch.object(assets.sys, 'platform', 'darwin'), \
                    patch('pwd.getpwuid', return_value=SimpleNamespace(pw_dir=str(home))), \
                    patch.dict(os.environ, RUNNER_NAME='mac-ci-arm64-03-Gin', AXIOM_RELEASE_MAC_ID='666',
                               RUNNER_ENVIRONMENT='self-hosted', GITHUB_JOB='native', GITHUB_EVENT_NAME='push',
                               GITHUB_REPOSITORY='Mostorm-Labs/axiom', GITHUB_ACTOR='luckievan',
                               GITHUB_TRIGGERING_ACTOR='luckievan', HOME=str(temp/'home'),
                               RUNNER_TEMP=str(temp), GITHUB_ENV=str(temp/'env')), \
                    patch.object(assets, 'release_assets', return_value=[
                        dict(id=i, size=len(data[k]), name=k) for i, k in enumerate(data, 1)]) as listing, \
                    patch.object(assets, 'transfer', side_effect=transfer):
                def stage(run):
                    os.environ['GITHUB_RUN_ID'] = str(run)
                    assets.stage('macos-arm64', 'metal')
                    mirror = temp/f'mirror-{run}'
                    self.assertEqual((mirror/'gpu/skia').read_bytes(), data['skia'])
                    shutil.rmtree(mirror)

                cache = assets.trusted_cache()
                self.assertEqual(cache, home/'.axiom-locked-assets-v1')
                self.assertEqual(cache.stat().st_mode & 0o777, 0o700)
                stage(1)
                self.assertEqual(len(downloads), 4)
                downloads.clear()
                stage(2)
                self.assertEqual(downloads, [])
                (cache/digest('skia')).write_bytes(b'xxxxx')
                stage(3)
                self.assertEqual(downloads, ['skia'])
                self.assertEqual(listing.call_count, 12)
                self.assertEqual({p.name for p in cache.iterdir()}, {digest(k) for k in data})
                shutil.rmtree(temp)
                self.assertEqual((cache/digest('skia')).read_bytes(), data['skia'])
                cache.chmod(0o755)
                with self.assertRaisesRegex(RuntimeError, 'Unsafe'):
                    assets.trusted_cache()
