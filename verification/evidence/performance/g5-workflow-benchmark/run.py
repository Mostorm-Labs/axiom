"""Run the G5 Web interaction benchmarks serially and index every result."""
import argparse
import json
import os
from pathlib import Path
import subprocess
import sys

HERE = Path(__file__).resolve().parent
SCALE = HERE.parent / 'g5-complex-scale'


def cases(args):
    smoke = args.profile == 'smoke'
    for suite in args.suites:
        if suite == 'viewport':
            boards = ['objects-1000-dense'] if smoke else [
                'objects-1000-dense', 'objects-10000-sparse', 'objects-10000-dense',
                'points-100000-sparse', 'document-total']
            fixtures = [SCALE / n if n == 'document-total' else SCALE / 'matrix' / n for n in boards]
            for fixture in fixtures + ([] if smoke else args.mixed_fixture):
                name = fixture.name
                motions = ['pinch-out', 'hand-reverse'] if smoke else [
                    'pinch-in', 'pinch-out', 'two-finger-pan', 'hand-reverse']
                for motion in motions:
                    target = args.out / name / motion
                    yield f'{name}-{motion}', target / 'result.json', {}, [
                        'viewport.mjs', '--base', args.url, '--fixture', str(fixture),
                        '--gesture', motion, '--out', str(target), '--revision', args.revision,
                        '--dpr', str(args.dpr), '--repeats', str(args.repeats)]
        if suite == 'ink':
            for count in ([1000] if smoke else [0, 1000, 10000]):
                for brush in (['round'] if smoke else ['round', 'chalk', 'crayon']):
                    target = args.out / f'ink-{count}-{brush}.json'
                    yield target.stem, target, {}, [
                        'ink.mjs', '--url', args.url, '--output', str(target), '--revision', args.revision,
                        '--counts', str(count), '--brushes', brush, '--dpr', str(args.dpr),
                        '--gestures', 'zoomOut,drag' if smoke else 'zoomIn,zoomOut,panX,panY,drag,pinchIn,pinchOut',
                        '--repeats', str(args.repeats)]
            if not smoke:
                for fixture in args.mixed_fixture:
                    metadata = json.loads((fixture / 'fixture.json').read_text())
                    for brush in ['round', 'chalk', 'crayon']:
                        target = args.out / f'ink-{fixture.name}-{brush}.json'
                        yield target.stem, target, {}, [
                            'ink.mjs', '--url', args.url, '--output', str(target), '--revision', args.revision,
                            '--layout', 'mixed', '--fixture', str(fixture),
                            '--counts', str(metadata['objects']), '--brushes', brush, '--dpr', str(args.dpr),
                            '--gestures', 'zoomIn,zoomOut,panX,panY,drag,pinchIn,pinchOut',
                            '--repeats', str(args.repeats)]
        if suite == 'objects':
            for fixture in args.mixed_fixture:
                target = args.out / f'objects-{fixture.name}.json'
                env = {'OBJECT_DPR': str(args.dpr), 'OBJECT_REPEATS': str(args.repeats)}
                if smoke:
                    env['OBJECT_CASES'] = 'shape,marquee'
                yield target.stem, target, env, ['objects.mjs', args.url, str(target), str(fixture)]


def main():
    p = argparse.ArgumentParser(description=__doc__)
    p.add_argument('--url', required=True, help='HTTPS root of the built SDK')
    p.add_argument('--revision', required=True, help='Full revision from sdk.readBuildInfo()')
    p.add_argument('--out', type=Path, required=True, help='New result directory')
    p.add_argument('--profile', choices=['smoke', 'matrix'], default='matrix')
    p.add_argument('--suites', choices=['viewport', 'ink', 'objects'], nargs='+',
                   default=['viewport', 'ink', 'objects'])
    p.add_argument('--mixed-fixture', type=Path, action='append', default=[])
    p.add_argument('--repeats', type=int, default=2)
    p.add_argument('--dpr', type=int, default=2)
    args = p.parse_args()
    if args.repeats < 1 or args.dpr < 1:
        p.error('DPR and repeats must be positive')
    if not args.mixed_fixture:
        counts = [100] if args.profile == 'smoke' else [1000, 10000]
        args.mixed_fixture = [HERE / 'fixtures' / f'mixed-{n}' for n in counts]
    args.out = args.out.resolve()
    if args.out.exists() and any(args.out.iterdir()):
        p.error('Choose an empty output directory to keep independent runs separate')
    args.out.mkdir(parents=True, exist_ok=True)
    args.mixed_fixture = [f.resolve() for f in args.mixed_fixture]
    index = {'profile': args.profile, 'revision': args.revision, 'dpr': args.dpr, 'cases': []}
    for label, output, env, cmd in cases(args):
        print(label, flush=True)
        r = subprocess.run(['node', str(HERE / cmd[0]), *cmd[1:]], env={
            **os.environ, 'AXIOM_EXPECTED_REVISION': args.revision, **env})
        index['cases'].append({'label': label, 'exitCode': r.returncode,
                               'result': str(output.relative_to(args.out)) if output.exists() else None})
        (args.out / 'index.json').write_text(json.dumps(index, indent=2)+'\n')
    return int(any(c['exitCode'] or c['result'] is None for c in index['cases']))


if __name__ == '__main__':
    sys.exit(main())
