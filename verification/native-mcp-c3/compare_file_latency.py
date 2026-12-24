#!/usr/bin/env python3
"""Small same-fixture cold-process comparison; measurements are not SLAs."""
import argparse
import json
import statistics
import sys
import tempfile
import time
from pathlib import Path
from selector_drill import Client, ROOT, SELECTOR


def summary(values):
    values.sort()
    return {'count': len(values), 'p50_ms': round(statistics.median(values), 3),
            'p95_ms': round(values[(95 * len(values) + 99) // 100 - 1], 3)}


def main():
    p = argparse.ArgumentParser(description=__doc__)
    p.add_argument('--native-bin', type=Path, required=True)
    p.add_argument('--node', type=Path, required=True)
    p.add_argument('--typescript-server', type=Path, required=True)
    p.add_argument('--iterations', type=int, default=10)
    a = p.parse_args()
    if not 1 <= a.iterations <= 100:
        p.error('iterations must be between 1 and 100')
    fixture = (ROOT / 'tools/axiom-cli/examples/scene.json').read_text()
    results = {}
    with tempfile.TemporaryDirectory(prefix='axiom-c3-perf-') as temp:
        directory = Path(temp).resolve()
        (directory / 'source.axiom.json').write_text(fixture)
        for backend in ('native', 'typescript'):
            times = {'open': [], 'save': [], 'process_total': []}
            for i in range(a.iterations):
                args = [sys.executable, str(SELECTOR), '--backend', backend]
                if backend == 'native':
                    args += ['--native-bin', str(a.native_bin)]
                else:
                    args += ['--node', str(a.node), '--typescript-server', str(a.typescript_server)]
                args += ['--', '--directory', str(directory), '--target', 'source.axiom.json',
                         '--output', f'{backend}{i}.axiom.json']
                start = time.monotonic()
                client = Client(args)
                try:
                    t = time.monotonic(); opened = client.call('open_board')
                    times['open'].append((time.monotonic() - t) * 1000)
                    t = time.monotonic(); client.call('save_as', {'revision': opened['revision']})
                    times['save'].append((time.monotonic() - t) * 1000)
                finally:
                    client.close()
                times['process_total'].append((time.monotonic() - start) * 1000)
            results[backend] = {name: summary(values) for name, values in times.items()}
        assert (directory / 'source.axiom.json').read_text() == fixture
    print(json.dumps({'scope': 'synthetic fixture, cold processes, local filesystem, sequential',
                      'results': results}, indent=2))


if __name__ == '__main__':
    main()
