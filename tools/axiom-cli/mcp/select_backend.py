#!/usr/bin/env python3
"""Explicit per-process MCP candidate selector. This program never retries calls."""
import argparse
import os
import subprocess
import sys


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--backend', required=True, choices=('native', 'typescript'))
    parser.add_argument('--native-bin', help='absolute path to the candidate executable')
    parser.add_argument('--node', help='absolute path to Node for the baseline')
    parser.add_argument('--typescript-server', help='absolute path to the baseline server.js')
    parser.add_argument('server_args', nargs=argparse.REMAINDER,
                        help='backend-specific arguments following --')
    args = parser.parse_args()
    if not args.server_args or args.server_args[0] != '--':
        parser.error('pass backend-specific arguments after --')
    server_args = args.server_args[1:]
    if args.backend == 'native':
        if not args.native_bin or args.node or args.typescript_server:
            parser.error('native requires only --native-bin')
        executable, argv = args.native_bin, [args.native_bin, 'mcp', *server_args]
    else:
        if args.native_bin or not args.node or not args.typescript_server:
            parser.error('typescript requires only --node and --typescript-server')
        executable, argv = args.node, [args.node, args.typescript_server, *server_args]
    if not all(os.path.isabs(p) for p in ([executable] if args.backend == 'native'
                                          else [executable, args.typescript_server])):
        parser.error('executable and server paths must be absolute')
    try:
        if os.name == 'nt':
            # Windows execv does not propagate the selected process's exit code.
            return subprocess.run(argv, executable=executable, check=False).returncode
        os.execv(executable, argv)
    except OSError as exc:
        print(f'backend startup failed: {exc}', file=sys.stderr)
        return 1


if __name__ == '__main__':
    sys.exit(main())
