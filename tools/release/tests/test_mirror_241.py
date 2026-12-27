"""Build 241 only. Simulate both external systems."""
import json
import os
from pathlib import Path
import tempfile
import unittest
from unittest.mock import patch

from tools.release import mirror_241 as m


class Mirror241(unittest.TestCase):
    def setUp(self):
        tmp = tempfile.TemporaryDirectory()
        self.addCleanup(tmp.cleanup)
        self.root = Path(tmp.name)
        for name in m.FILES:
            (self.root / name).write_bytes(b'x' * 1000)
        self.entries = []
        self.statuses = []
        self.files = []
        self.updates = []
        self.enterContext(patch.dict(os.environ, MOSAPI_PRODUCT_ID='659', MOSAPI_TOKEN='dummy'))
        self.enterContext(patch.object(m, 'api', side_effect=self.github))
        self.enterContext(patch.object(m, 'pages', side_effect=lambda p:
                                       self.entries if p.startswith('deployments?') else self.statuses))
        self.enterContext(patch.object(m, 'request', side_effect=self.cms))

    def github(self, path, body):
        if path == 'deployments':
            self.entries.append(dict(body, sha=m.REVISION_241, id=1))
            return self.entries[-1]
        self.statuses.append(dict(body, id=len(self.statuses)))
        return self.statuses[-1]

    def cms(self, path, body=None, mime=None):
        if path.startswith('updates?'):
            self.assertIn('preview', path)
            return dict(meta=dict(pagination=dict(total=len(self.updates))),
                        data=[dict(id=11) for _ in self.updates])
        if path == 'upload':
            self.assertIn(b'"folder": "562"', body)
            self.files.append(body)
            return [dict(id=len(self.files))]
        if path == 'updates':
            self.assertEqual(len(self.files), 8)
            self.updates.append(json.loads(body)['data'])
            return dict(data=dict(id=11))
        self.assertTrue(path.startswith('updates/11?'))
        payload, = self.updates
        files = [dict(f, file=dict(data=dict(f['file'], attributes=dict(size=1)))) for f in payload['otaFiles']]
        return dict(data=dict(id=11, attributes=dict(payload, products=dict(data=[dict(id=659)]), otaFiles=files)))

    def test_pins_and_product(self):
        with self.assertRaises(m.DeliveryError):
            m.update(self.root)
        with patch.dict(os.environ, MOSAPI_PRODUCT_ID='562'), self.assertRaises(m.DeliveryError):
            m.update(self.root)
        self.assertFalse(self.entries)
        self.assertEqual(m.bearer('Bearer abc'), m.bearer('abc'))

    @patch.object(m, 'check_files')
    def test_existing_without_receipt(self, check):
        self.updates.append({})
        with self.assertRaises(m.DeliveryError):
            m.update(self.root)
        self.assertFalse(self.files)

    @patch.object(m, 'check_files')
    def test_retry(self, check):
        m.update(self.root)
        payload, = self.updates
        self.assertEqual((payload['version'], payload['state'], payload['type']), ('v2.10.8', 'alpha', 'optional'))
        payload['state'] = 'release'
        m.update(self.root)
        self.assertEqual(len(self.files), 8)
        self.assertEqual(len(self.updates), 1)
        self.assertEqual(payload['state'], 'release')

    @patch.object(m, 'check_files')
    def test_ambiguous_upload(self, check):
        with patch.object(m, 'upload', side_effect=TimeoutError), self.assertRaises(TimeoutError):
            m.update(self.root)
        with self.assertRaisesRegex(m.DeliveryError, 'Uncertain'):
            m.update(self.root)
        self.assertFalse(self.files)
