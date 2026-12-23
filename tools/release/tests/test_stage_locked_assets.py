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
