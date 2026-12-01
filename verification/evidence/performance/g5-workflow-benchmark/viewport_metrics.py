"""Summarize compositor images and input delivery for a measured gesture."""
import argparse
import importlib.util
import json
from pathlib import Path

decoder = Path(__file__).resolve().parent.parent / 'g5-perceptible-stalls/navigation/analyze.py'
spec = importlib.util.spec_from_file_location('g5_navigation_pixels', decoder)
pixels = importlib.util.module_from_spec(spec)
spec.loader.exec_module(pixels)


def visible_changes(shots, start, folder):
    if not shots:
        return [], True
    prior = max((s for s in shots if s['t'] <= start), key=lambda s: s['t'])
    former = pixels.rgb(folder / prior['name'])
    baseline = former
    assert max(baseline) - min(baseline) > 8, 'baseline is blank'
    times = []
    for shot in shots:
        if shot['t'] <= start:
            continue
        current = pixels.rgb(folder / shot['name'])
        if pixels.diff(former, current) >= len(current) / 3 * .001:
            times.append(shot['t'])
        former = current
    return times, bool(times and pixels.diff(baseline, former) >= len(former) / 3 * .001)


def metrics(row, folder, camera_only):
    inputs = row['observed']['inputs']
    start = inputs[0]
    times, changed_from_baseline = visible_changes(row['shots'], start, folder)
    end = row['release']
    frames = [s[0] for s in row['observed']['rafs']]
    camera = row['observed']['camera']
    anchor_time = next((t for t, v in row['observed']['rafs'] if t >= start
                        and pixels.equivalent(v, camera)), None)
    assert anchor_time is not None
    while_dragging = [t for t in times if t <= end]
    return {
        'run': row['run'] + 1,
        **({'visit': row['visit']} if row.get('visit') else {}),
        'pixelStatus': 'camera-only' if camera_only else ('verified' if changed_from_baseline and times else 'inconclusive'),
        'firstVisualMs': round(times[0] - start, 1) if times else None,
        'finalSubmittedCameraMs': round(anchor_time - start, 1),
        'duringInputChanges': len(while_dragging) if not camera_only else None,
        'gestureMs': round(end - start, 1),
        'maxVisualGapDuringDragMs': round(max(b-a for a, b in zip(
            [start]+while_dragging, while_dragging+[end])), 1) if times else None,
        'lastChangeAfterReleaseMs': round(max(0, times[-1]-end), 1) if times else None,
        'maxRafGapMs': round(max((b-a for a, b in zip(frames, frames[1:])
                                  if b >= start and a <= end), default=0), 1),
        'maxInputAckMs': max(x['ack']-x['sent'] for x in row['sends']),
        'sendAckOffsetsMs': [[round(x['sent']-start, 1), round(x['ack']-start, 1)] for x in row['sends']],
        'deliveredPointerMoves': len(inputs),
        'cameraBefore': row['pre']['camera'],
        'cameraAfter': row['observed']['camera'],
        'frameChangeMs': [round(t-start, 1) for t in times],
    }


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument('folder', type=Path)
    folder = parser.parse_args().folder
    report = json.loads((folder / 'capture.json').read_text())
    report['rows'] = [metrics(row, folder, report.get('cameraOnly', False)) for row in report['rows']]
    (folder / 'result.json').write_text(json.dumps(report, indent=2)+'\n')
    print(report['fixture'], report['gesture'],
          [(r['firstVisualMs'], r['maxVisualGapDuringDragMs']) if 'visit' not in r else
           (r['visit'], r['firstVisualMs'], r['maxVisualGapDuringDragMs']) for r in report['rows']])
    if any(r['pixelStatus'] == 'inconclusive' for r in report['rows']):
        raise SystemExit('No verified image change from baseline; inspect capture.json and retry')


if __name__ == '__main__':
    main()
