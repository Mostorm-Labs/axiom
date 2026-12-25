#!/usr/bin/env python3
"""Stage a matching W1 SDK and serve an isolated, loopback-only playground."""
import argparse
import functools
import http.server
import pathlib
import signal
import shutil
import sys
import tempfile
import threading


class PlaygroundServer(http.server.ThreadingHTTPServer):
    # A cold SDK load opens many module connections at once.  Keep the accept
    # queue bounded but large enough for that burst even on Python versions
    # whose TCPServer default is five.
    request_queue_size = max(128, http.server.ThreadingHTTPServer.request_queue_size)


def main():
    def stop(_signum, _frame):
        raise KeyboardInterrupt

    if hasattr(signal, 'SIGTERM'):
        signal.signal(signal.SIGTERM, stop)
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--web-sdk', required=True, type=pathlib.Path,
                        help='matching W1 build sdk/web directory')
    parser.add_argument('--port', type=int, default=4187)
    parser.add_argument('--shutdown-on-stdin', action='store_true', help=argparse.SUPPRESS)
    args = parser.parse_args()
    sdk = args.web_sdk.resolve()
    if not all((sdk / name).is_file() for name in ('axiom.mjs', 'axiom.wasm', 'axiom.d.mts')):
        parser.error('SDK directory must contain matching axiom.mjs, axiom.wasm and axiom.d.mts')
    if 'createWebCommandClient' not in (sdk / 'axiom.mjs').read_text(encoding='utf-8'):
        parser.error('SDK must export the W1 createWebCommandClient API')
    source = pathlib.Path(__file__).resolve().parent
    with tempfile.TemporaryDirectory(prefix='axiom-web-cli-') as temp:
        root = pathlib.Path(temp)
        for name in ('index.html', 'style.css', 'main.mjs', 'cli.mjs'):
            shutil.copy2(source / name, root / name)
        shutil.copytree(sdk, root / 'sdk')
        handler = functools.partial(http.server.SimpleHTTPRequestHandler, directory=str(root))
        with PlaygroundServer(('127.0.0.1', args.port), handler) as server:
            if args.shutdown_on_stdin:
                def wait_for_shutdown():
                    sys.stdin.readline()
                    server.shutdown()
                threading.Thread(target=wait_for_shutdown, daemon=True).start()
            print(f'Open http://127.0.0.1:{server.server_port}/ (Ctrl+C to stop)', flush=True)
            try:
                server.serve_forever()
            except KeyboardInterrupt:
                pass


if __name__ == '__main__':
    main()
