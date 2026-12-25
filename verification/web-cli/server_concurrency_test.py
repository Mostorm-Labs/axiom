#!/usr/bin/env python3
"""Exercise W2's actual local server through a controlled cold connection burst."""
import concurrent.futures
from collections import Counter
import hashlib
import http.client
import os
from pathlib import Path
import re
import select
import signal
import socket
import subprocess
import sys
import tempfile
import threading
import time
import unittest
from urllib.parse import urlsplit

ROOT = Path(__file__).resolve().parents[2]
SERVER = ROOT / 'demos/web-cli/serve.py'
MODULES = ('axiom.mjs', 'internal/anchor-layer.mjs',
           'api/internal/scene-json.mjs', 'api/internal/web-commands.mjs')
CLIENTS = 40
# Observe the actual listen call while preserving the real server and socket.
TRACE_LISTEN = '''import runpy, socket, sys
original = socket.socket.listen
def listen(sock, backlog):
    print('W10A_LISTEN=' + str(backlog), file=sys.stderr, flush=True)
    return original(sock, backlog)
socket.socket.listen = listen
sys.argv = sys.argv[1:]
runpy.run_path(sys.argv[0], run_name='__main__')
'''


@unittest.skipUnless(hasattr(signal, 'SIGSTOP') and hasattr(signal, 'SIGCONT'),
                     'controlled accept pause requires POSIX signals')
class PlaygroundServerBurst(unittest.TestCase):
    def test_real_modules_survive_a_bounded_burst_and_server_cleans_up(self):
        with tempfile.TemporaryDirectory(prefix='axiom-w2-burst-') as temporary:
            root = Path(temporary).resolve()
            supplied = os.environ.get('AXIOM_W1_WEB_SDK')
            if supplied:
                sdk = Path(supplied).resolve(strict=True)
            else:
                sdk = root / 'synthetic-sdk'
                for item in (*MODULES, 'axiom.wasm', 'axiom.d.mts'):
                    f = sdk / item
                    f.parent.mkdir(parents=True, exist_ok=True)
                    f.write_text('createWebCommandClient ' + item, encoding='utf-8')
            expected = {name: hashlib.sha256((sdk / name).read_bytes()).digest() for name in MODULES}
            # Each iteration starts a fresh process and its own SDK staging directory.
            for iteration in range(3):
                with self.subTest(iteration=iteration + 1):
                    stage = root / f'staging-{iteration}'
                    stage.mkdir()
                    env = {**os.environ, 'TMPDIR': str(stage), 'TEMP': str(stage), 'TMP': str(stage)}
                    process = subprocess.Popen(
                        [sys.executable, '-u', '-c', TRACE_LISTEN, str(SERVER), '--web-sdk', str(sdk),
                         '--port', '0', '--shutdown-on-stdin'], cwd=ROOT, env=env,
                        stdin=subprocess.PIPE, stdout=subprocess.PIPE, stderr=subprocess.PIPE, text=True)
                    stopped = False
                    try:
                        ready, _, _ = select.select([process.stdout], [], [], 20)
                        self.assertTrue(ready, 'server did not announce readiness')
                        line = process.stdout.readline().strip()
                        self.assertTrue(line.startswith('Open http://127.0.0.1:'), line)
                        address = urlsplit(line.split()[1])
                        gate = threading.Barrier(CLIENTS + 1)

                        def request(index):
                            name = MODULES[index % len(MODULES)]
                            connection = http.client.HTTPConnection(address.hostname, address.port, timeout=8)
                            try:
                                gate.wait(timeout=10)
                                connection.request('GET', '/sdk/' + name, headers={'Connection': 'close'})
                                response = connection.getresponse()
                                data = response.read()
                                if response.status != 200 or hashlib.sha256(data).digest() != expected[name]:
                                    return 'invalid response: ' + name
                                return 'ok'
                            except Exception as error:
                                return type(error).__name__ + ': ' + str(error)
                            finally:
                                connection.close()

                        with concurrent.futures.ThreadPoolExecutor(max_workers=CLIENTS) as pool:
                            os.kill(process.pid, signal.SIGSTOP)
                            stopped = True
                            futures = [pool.submit(request, index) for index in range(CLIENTS)]
                            gate.wait(timeout=10)
                            time.sleep(.5)  # Hold accept briefly while the burst arrives.
                            os.kill(process.pid, signal.SIGCONT)
                            stopped = False
                            outcomes = Counter(future.result(timeout=15) for future in futures)
                        self.assertEqual(outcomes, {'ok': CLIENTS}, outcomes)
                    finally:
                        if stopped and process.poll() is None:
                            os.kill(process.pid, signal.SIGCONT)
                        try:
                            _, stderr = process.communicate('\n', timeout=15)
                        except subprocess.TimeoutExpired:
                            process.kill()
                            _, stderr = process.communicate(timeout=10)
                            self.fail('server did not terminate after stdin shutdown: ' + stderr[-2000:])
                    self.assertEqual(process.returncode, 0, stderr[-2000:])
                    match = re.search(r'W10A_LISTEN=(\d+)', stderr)
                    self.assertIsNotNone(match, stderr[-2000:])
                    self.assertGreaterEqual(int(match.group(1)), CLIENTS)
                    self.assertEqual(list(stage.iterdir()), [], 'staged SDK survived shutdown')
                    with socket.socket() as probe:
                        probe.settimeout(2)
                        self.assertNotEqual(probe.connect_ex((address.hostname, address.port)), 0,
                                            'server port remained open after shutdown')
                    print(f'round={iteration + 1} backlog={match.group(1)} responses={dict(outcomes)} sdk={"real" if supplied else "synthetic"}', flush=True)


if __name__ == '__main__':
    unittest.main()
