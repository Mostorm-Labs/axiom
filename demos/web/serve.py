#!/usr/bin/env python3
"""Serve the external SDK demo with explicit WebAssembly and module MIME types."""
import argparse
from functools import partial
from http.server import SimpleHTTPRequestHandler, ThreadingHTTPServer
from pathlib import Path
from socketserver import TCPServer
import ssl


class DemoServer(ThreadingHTTPServer):
    def server_bind(self):
        # HTTPServer resolves the bound address before the caller can announce
        # readiness. This static server needs only the actual address and port.
        TCPServer.server_bind(self)
        self.server_name, self.server_port = self.server_address[:2]


class DemoHandler(SimpleHTTPRequestHandler):
    extensions_map = {
        **SimpleHTTPRequestHandler.extensions_map,
        '.mjs': 'text/javascript',
        '.js': 'text/javascript',
        '.wasm': 'application/wasm',
        '.data': 'application/octet-stream',
    }

    def end_headers(self):
        if self.server.cross_origin_isolated:
            self.send_header('Cross-Origin-Opener-Policy', 'same-origin')
            self.send_header('Cross-Origin-Embedder-Policy', 'require-corp')
        super().end_headers()


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--directory', type=Path, default=Path(__file__).resolve().parent)
    parser.add_argument('--host', default='127.0.0.1', help='Bind address (0.0.0.0 for LAN access)')
    parser.add_argument('--port', type=int, default=4186)
    parser.add_argument('--cross-origin-isolated', action='store_true',
                        help='Enable shared WebAssembly memory for the pthread SDK')
    parser.add_argument('--tls-cert', type=Path, help='PEM certificate for HTTPS')
    parser.add_argument('--tls-key', type=Path, help='PEM private key for HTTPS')
    args = parser.parse_args()
    if (args.tls_cert is None) != (args.tls_key is None):
        parser.error('--tls-cert and --tls-key must be provided together')
    directory = args.directory.resolve(strict=True)
    if not directory.is_dir():
        parser.error('directory must exist')
    entry = 'index.html' if (directory / 'index.html').is_file() else 'example.html'
    if not (directory / entry).is_file():
        parser.error('directory must contain index.html or example.html')
    tls_context = None
    if args.tls_cert is not None:
        tls_context = ssl.SSLContext(ssl.PROTOCOL_TLS_SERVER)
        tls_context.load_cert_chain(args.tls_cert, args.tls_key)
    with DemoServer((args.host, args.port), partial(DemoHandler, directory=str(directory))) as server:
        server.cross_origin_isolated = args.cross_origin_isolated
        scheme = 'http'
        if tls_context is not None:
            # Let each request thread drive its handshake. An idle browser
            # preconnection must leave the listener free to accept other clients.
            server.socket = tls_context.wrap_socket(
                server.socket, server_side=True, do_handshake_on_connect=False)
            scheme = 'https'
        url_host = '127.0.0.1' if args.host == '0.0.0.0' else args.host
        suffix = '' if entry == 'index.html' else entry
        print(f'{scheme}://{url_host}:{server.server_port}/{suffix}', flush=True)
        server.serve_forever()


if __name__ == '__main__':
    main()
