"""Exercise native source gate with synthetic needs results."""
import os
from pathlib import Path
import subprocess
import unittest


class NativeSourceGate(unittest.TestCase):
    def test_required_automatic_producer_fails_closed(self):
        root = Path(__file__).resolve().parents[3]
        text = (root/'.github/workflows/rn-execute.yml').read_text()
        job = text.split('  native-required:\n', 1)[1].split('  # An assignment', 1)[0]
        self.assertIn('always()', job)
        script = '\n'.join(line[10:] for line in job.split('        run: |\n', 1)[1].splitlines())
        for gate, native, packet, expected in (
            ('success', 'success', 'packet', 0), ('success', 'skipped', '', 1),
            ('failure', 'skipped', '', 1), ('cancelled', 'cancelled', '', 1),
            ('success', 'failure', '', 1), ('success', 'success', '', 1)):
            with self.subTest(gate=gate, native=native, packet=packet):
                result = subprocess.run(['bash', '-e', '-c', script], capture_output=True,
                                        env=os.environ | {'GATE':gate, 'NATIVE':native, 'PACKET':packet})
                self.assertEqual(result.returncode, expected)

    def test_source_gate_accepts_only_the_selected_success(self):
        root = Path(__file__).resolve().parents[3]
        text = (root/'.github/workflows/rn-execute.yml').read_text()
        gate = text.split('  source-gate:\n', 1)[1].split('  standalone:\n', 1)[0]
        body = gate.split('        run: |\n', 1)[1]
        script = '\n'.join(line[10:] for line in body.splitlines())
        for auto, legacy, automatic, expected in (
            ('true','skipped','success',0), ('false','success','skipped',0),
            ('true','success','success',1), ('true','skipped','failure',1),
            ('true','skipped','cancelled',1), ('false','failure','skipped',1),
            ('false','success','success',1)):
            with self.subTest(auto=auto, legacy=legacy, automatic=automatic):
                result = subprocess.run(['bash','-e','-c',script], env=os.environ | {
                    'AUTO':auto, 'LEGACY':legacy, 'AUTOMATIC':automatic}, capture_output=True)
                self.assertEqual(result.returncode, expected)
