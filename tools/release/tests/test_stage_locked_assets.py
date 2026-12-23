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
