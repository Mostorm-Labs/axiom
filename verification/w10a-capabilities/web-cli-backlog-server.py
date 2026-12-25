#!/usr/bin/env python3
"""Run the supplied Python server with a larger HTTP accept backlog for comparison."""
import http.server
import runpy
import sys

http.server.ThreadingHTTPServer.request_queue_size = 128
sys.argv = sys.argv[1:]
if sys.argv and sys.argv[0] == '-u':
    sys.argv.pop(0)
if not sys.argv:
    raise SystemExit('missing server script')
runpy.run_path(sys.argv[0], run_name='__main__')
