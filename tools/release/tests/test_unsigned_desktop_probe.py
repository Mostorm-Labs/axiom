"""Isolated replay of the synthetic desktop payload, without a scheduler or real SDK."""
import hashlib
import json
from pathlib import Path
import runpy
import shutil
import subprocess
import sys
import tempfile
import unittest
from unittest.mock import patch
import zipfile

SCRIPTS = Path(__file__).resolve().parents[3]/'.github/desktop'
PROBE = runpy.run_path(str(SCRIPTS/'unsigned_probe.py'))


class DesktopProbe(unittest.TestCase):
    @unittest.skipUnless(shutil.which('pwsh'), 'PowerShell fixture')
    def test_endpoint_outcomes_before_cleanup(self):
        fixture = Path(__file__).with_name('unsigned-probe-fixture.ps1')
        subprocess.run(['pwsh','-NoProfile','-NonInteractive','-File',str(fixture)],
                       cwd=SCRIPTS.parents[1],check=True,timeout=30)

    def test_no_fallback_to_stale_tools(self):
        with tempfile.TemporaryDirectory() as tmp:
            root = Path(tmp)
            (root/'tools').mkdir()
            (root/'tools/python.exe').write_bytes(b'unverified')
            with self.assertRaises(ValueError):
                PROBE['prepare'](root, SCRIPTS, '42', 'a'*40)
            self.assertFalse((root/'request.zip').exists())

    def test_fixed_packet_and_response_stages(self):
        for case in ('ok','digest','session','compiler'):
            with self.subTest(case=case), tempfile.TemporaryDirectory() as tmp:
                root = Path(tmp)
                tools = root/'runtime/EXE/tools'
                tools.mkdir(parents=True)
                (tools/'python.exe').write_bytes(b'fixture')
                (root/'runtime/py.zip').write_bytes(b'excluded')
                (root/'private.bin').write_bytes(b'excluded')
                PROBE['prepare'](root, SCRIPTS, '42', 'a'*40)
                packet = root/'request.zip'
                dst = root/'payload'
                with zipfile.ZipFile(packet) as z:
                    self.assertEqual(set(z.namelist()), {'request.json','worker.py','consumer.py','probe.txt','py/python.exe'})
                    z.extractall(dst)
                pin = hashlib.sha256(packet.read_bytes()).hexdigest()
                response = root/'response.json'
                response.touch()
                with patch.object(sys,'version_info',(3,12,10)), \
                        patch('runpy.run_path',return_value={'session':lambda:0 if case=='session' else 1}), \
                        patch('shutil.which',return_value='other' if case=='compiler' else '14.51.cl.exe'):
                    result = PROBE['consume'](dst,packet,'0'*64 if case=='digest' else pin)
                self.assertEqual(result,int(case!='ok'))
                record = json.loads(response.read_bytes())
                self.assertEqual(record['stage'],dict(ok='complete',digest='response',session='desktop',compiler='compiler')[case])
                self.assertEqual(record['run'],'42')
                self.assertEqual(record['sha'],'a'*40)
