#!/usr/bin/env python3
"""Run the playground server with bounded, metadata-only test diagnostics."""
import http.server
import importlib.util
import json
from pathlib import Path
import re
import sys
import threading
import time
from urllib.parse import urlsplit

PREFIX = 'AXIOM_TRACE '
LOCK = threading.Lock()


def emit(event, **fields):
    with LOCK:
        print(PREFIX + json.dumps(dict(time=round(time.time() * 1000), event=event, **fields)),
              file=sys.stderr, flush=True)


def safe_path(raw):
    path = urlsplit(raw).path
    if '..' not in path and re.fullmatch(r'/(?:sdk/[A-Za-z0-9_./-]{1,160}|(?:|main\.mjs|cli\.mjs|style\.css|favicon\.ico))', path):
        return path
    return '<other>'


class Handler(http.server.SimpleHTTPRequestHandler):
    def parse_request(self):
        valid = super().parse_request()
        if valid:
            emit('request', peer=self.client_address[1], path=safe_path(self.path),
                 method=self.command if self.command in ('GET', 'HEAD') else 'other')
        return valid

    def log_message(self, *_args):
        pass  # The default logger can include arbitrary request text.

    def log_request(self, code='-', size='-'):
        emit('response', peer=self.client_address[1], path=safe_path(self.path), status=code)


def main():
    source = Path(__file__).resolve().parents[2] / 'demos/web-cli/serve.py'
    spec = importlib.util.spec_from_file_location('axiom_playground_server', source)
    module = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(module)
    original = module.PlaygroundServer

    class Server(original):
        def process_request(self, request, address):
            emit('accept', peer=address[1])
            return super().process_request(request, address)

        def shutdown_request(self, request):
            try:
                peer = request.getpeername()[1]
            except OSError:
                peer = None
            emit('connection_close', peer=peer)
            return super().shutdown_request(request)

        def handle_error(self, request, address):
            emit('exception', peer=address[1], kind=type(sys.exc_info()[1]).__name__)

        def shutdown(self):
            emit('shutdown_requested')
            return super().shutdown()

        def server_close(self):
            emit('server_close')
            return super().server_close()

    module.PlaygroundServer = Server
    module.http.server.SimpleHTTPRequestHandler = Handler
    emit('server_start')
    try:
        module.main()
    except BaseException as error:
        emit('server_exception', kind=type(error).__name__)
        raise
    finally:
        emit('server_end')


if __name__ == '__main__':
    main()
