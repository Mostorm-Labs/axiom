"""List perceptible delays in a G5 workflow index or per-suite result files."""
import argparse
from collections import defaultdict
import json
from pathlib import Path

METRICS = {
    'viewport': {'firstVisualMs': 'first changed image', 'maxVisualGapDuringDragMs': 'image hold during drag',
                 'maxRafGapMs': 'browser frame gap'},
    'objects': {'firstMoveToImageMs': 'first changed image', 'longestImageHoldDuringDragMs': 'image hold during drag',
                'upDeliveryDelayMs': 'release input delivery', 'upToNextRafMs': 'release to next frame'},
    'ink': {'firstVisibleMs': 'first visible camera movement', 'upToNavigationMs': 'pen release to navigation input',
            'navigationMaxRafGapMs': 'browser frame gap'},
}


def inspect(path, samples, errors):
    data = json.loads(path.read_text())
    if 'cases' in data:
        for item in data['cases']:
            if item['result']:
                inspect(path.parent / item['result'], samples, errors)
            if item['exitCode'] or not item['result']:
                errors.append((item['label'], 'runner failed or result missing'))
        return
    for row in data['rows']:
        if 'pixelStatus' in row or 'firstVisualMs' in row:
            suite = 'viewport'
            name = (row.get('fixture') or data['fixture'], row.get('gesture') or data['gesture'])
            if row.get('visit'):
                name += (row['visit'],)
        elif 'type' in row and 'fixture' in row:
            suite = 'objects'
            name = (row['fixture'], row['type'])
        else:
            suite = 'ink'
            name = (row.get('layout', 'dense'), str(row['count']), row['brush'], row['gesture'],
                    row.get('transition', 'immediate'))
        fixture_hash = row.get('fixtureSha256') or row.get('sha256') or data.get('sha256')
        if not fixture_hash and suite == 'objects':
            fixture_hash = next((f['sha256'] for f in data.get('fixtures', []) if f['name'] == row['fixture']), None)
        scope = (data['revision'], data['browser'], str(row.get('dpr', data.get('dpr'))),
                 suite, *name, (fixture_hash or 'no-snapshot')[:12])
        if row.get('pixelStatus') == 'inconclusive' or row.get('error') or row.get('status') == 'invalid':
            errors.append(('/'.join(scope[3:]), row.get('error', 'pixel result inconclusive')))
            continue
        if row.get('pixelStatus') == 'camera-only' or row.get('captureCompositor', data.get('captureCompositor')) is False:
            scope += ('camera-only',)
        if suite == 'ink':
            scope += (f"initial-idle-{row.get('settle', 'unknown')}ms",)
        for key, label in METRICS[suite].items():
            if key == 'upToNavigationMs' and row.get('transition') == 'settled':
                continue
            value = row.get(key)
            if value is not None:
                samples[(*scope, label)].append(value)


def main():
    p = argparse.ArgumentParser(description=__doc__)
    p.add_argument('files', nargs='+', type=Path, help='index.json or individual result JSONs')
    p.add_argument('--threshold-ms', type=float, default=250)
    args = p.parse_args()
    samples, errors = defaultdict(list), []
    for path in args.files:
        inspect(path, samples, errors)
    alerts = sorted(((max(v), k, v) for k, v in samples.items() if max(v) >= args.threshold_ms), reverse=True)
    for _, key, values in alerts:
        hits = sum(v >= args.threshold_ms for v in values)
        print(f"{hits}/{len(values)} >= {args.threshold_ms:g} ms | {key[0][:9]} {key[1]} DPR{key[2]} | "
              f"{' / '.join(key[3:])} | {min(values):.0f}–{max(values):.0f} ms")
    for label, reason in errors:
        print(f'INCOMPLETE | {label} | {reason}')


if __name__ == '__main__':
    main()
