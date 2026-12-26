from contextlib import contextmanager
from pathlib import Path
import queue
import subprocess
import sys
import tempfile
import threading
import unittest
from urllib.request import urlopen


SCRIPT = Path(__file__).resolve().parents[2] / 'demos/web/serve.py'


@contextmanager
def running_server(root, *server_args, script=SCRIPT, timeout=10):
    # A full stderr pipe must not stall a child before it announces its URL.
    with tempfile.TemporaryFile(mode='w+t') as errors, subprocess.Popen(
            [sys.executable, str(script), '--directory', str(root), '--port', '0', *server_args],
            stdout=subprocess.PIPE, stderr=errors, text=True) as process:
        output = queue.Queue()
        reader = threading.Thread(target=lambda: output.put(process.stdout.readline()), daemon=True)
        reader.start()
        try:
            try:
                url = output.get(timeout=timeout).strip()
            except queue.Empty:
                raise TimeoutError(f'Demo server did not announce its URL within {timeout}s') from None
            if not url:
                errors.seek(0)
                raise RuntimeError('Demo server closed stdout before startup: ' + errors.read(4096))
            yield url
        finally:
            if process.poll() is None:
                process.terminate()
                try:
                    process.wait(timeout=5)
                except subprocess.TimeoutExpired:
                    process.kill()
                    process.wait(timeout=5)
            reader.join(timeout=5)


def verify_entry(root, entry, *server_args, script=SCRIPT):
    with running_server(root, *server_args, script=script) as url:
        check = unittest.TestCase()
        suffix = '/' if entry == 'index.html' else '/example.html'
        check.assertRegex(url, r'^http://127\.0\.0\.1:[1-9][0-9]*/')
        check.assertTrue(url.endswith(suffix), url)
        base = url.removesuffix('example.html')
        for name, mime in ((entry, 'text/html'), ('axiom.mjs', 'text/javascript'), ('axiom.wasm', 'application/wasm')):
            with urlopen(url if name == entry else base + name, timeout=5) as response:
                check.assertEqual(response.status, 200)
                check.assertEqual(response.headers['Content-Type'], mime)
                check.assertEqual(response.read(), (root / name).read_bytes())


class StandaloneServerTest(unittest.TestCase):
    def _serves_entry(self, entry, *server_args, script=SCRIPT):
        with tempfile.TemporaryDirectory(prefix='axiom-js-server-') as temp:
            root = Path(temp)
            (root / entry).write_text('<title>SDK</title>', encoding='utf-8')
            (root / 'axiom.mjs').write_text('export const version=1;', encoding='utf-8')
            (root / 'axiom.wasm').write_bytes(b'\0asm')
            verify_entry(root, entry, *server_args, script=script)

    def test_example_only_package_starts_and_serves_modules(self):
        self._serves_entry('example.html')

    def test_legacy_index_package_retains_root_url(self):
        self._serves_entry('index.html')

    def test_wildcard_listener_starts_and_serves_modules(self):
        self._serves_entry('example.html', '--host', '0.0.0.0')

    def test_numeric_listeners_never_wait_for_reverse_dns(self):
        with tempfile.TemporaryDirectory() as temp:
            probe = Path(temp) / 'no_reverse.py'
            probe.write_text(
                "import runpy, sys\n"
                "def reject(event, args):\n"
                "    if event == 'socket.gethostbyaddr':\n"
                "        raise AssertionError('unexpected reverse lookup')\n"
                "sys.addaudithook(reject)\n"
                f"runpy.run_path({str(SCRIPT)!r}, run_name='__main__')\n",
                encoding='utf-8')
            for host in ('127.0.0.1', '0.0.0.0'):
                with self.subTest(host=host):
                    self._serves_entry('example.html', '--host', host, script=probe)

    def test_early_exit_reports_error(self):
        with tempfile.TemporaryDirectory() as temp:
            with self.assertRaisesRegex(RuntimeError, 'must contain index.html or example.html'):
                with running_server(temp):
                    self.fail('empty Demo was served')

    def test_stalled_child_times_out(self):
        with tempfile.TemporaryDirectory() as temp:
            script = Path(temp) / 'stall.py'
            script.write_text('import time; time.sleep(60)\n', encoding='utf-8')
            with self.assertRaisesRegex(TimeoutError, 'did not announce'):
                with running_server(temp, script=script, timeout=0.2):
                    self.fail('stalled server announced a URL')

    def test_incomplete_tls_configuration_is_rejected(self):
        for flag in ('--tls-cert', '--tls-key'):
            with self.subTest(flag=flag):
                process = subprocess.run(
                    [sys.executable, str(SCRIPT), flag, 'certificate.pem'],
                    capture_output=True, text=True, timeout=10)
                self.assertEqual(process.returncode, 2)
                self.assertIn('--tls-cert and --tls-key', process.stderr)


if __name__ == '__main__':
    if len(sys.argv) == 3 and sys.argv[1] == '--demo':
        directory = Path(sys.argv[2]).resolve(strict=True)
        verify_entry(directory, 'index.html', script=directory / 'serve.py')
    else:
        unittest.main()
