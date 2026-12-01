"""Read local CDP PNGs, emit audit-ready pixel change counts and input/camera timing."""

import argparse
import hashlib
import json
import math
from pathlib import Path
import struct
import zlib


def rgb(path):
    data = path.read_bytes()
    assert data[:8] == b'\x89PNG\r\n\x1a\n'
    width, height, depth, kind, compression, filtering, interlace = struct.unpack('>IIBBBBB', data[16:29])
    assert (depth, kind, compression, filtering, interlace) == (8, 2, 0, 0, 0)
    pos, compressed = 8, bytearray()
    while pos < len(data):
        size, name = struct.unpack_from('>I4s', data, pos)
        if name == b'IDAT':
            compressed.extend(data[pos+8:pos+8+size])
        pos += size+12
    decoded = zlib.decompress(compressed)
    row_bytes = width*3
    assert len(decoded) == (row_bytes+1)*height
    result, previous = bytearray(), bytearray(row_bytes)
    for i in range(height):
        offset = i*(row_bytes+1)
        mode = decoded[offset]
        row = bytearray(decoded[offset+1:offset+1+row_bytes])
        for x, value in enumerate(row):
            left = row[x-3] if x>=3 else 0
            above = previous[x]
            corner = previous[x-3] if x>=3 else 0
            if mode == 0:
                break
            if mode == 1:
                predictor = left
            elif mode == 2:
                predictor = above
            elif mode == 3:
                predictor = (left+above)//2
            elif mode == 4:
                p = left+above-corner
                a,b,c = abs(p-left),abs(p-above),abs(p-corner)
                predictor = left if a<=b and a<=c else above if b<=c else corner
            else:
                raise ValueError('unknown PNG filter')
            row[x] = (value+predictor)&255
        result.extend(row)
        previous = row
    return bytes(result)


def diff(a, b):
    assert len(a)==len(b)
    return sum(any(abs(a[i+c]-b[i+c])>8 for c in range(3)) for i in range(0,len(a),3))


def equivalent(view, camera):
    return view and abs(view[0]-camera['scale'])<1e-4 and abs(view[4]-camera['x'])<.03 and abs(view[5]-camera['y'])<.03


def analyze(folder):
    report=json.loads((folder/'probe.json').read_text())
    results=[]
    for index,r in enumerate(report['runs']):
        t0=r['inputs'][0]['t']
        last=r['inputs'][-1]['done']-t0
        shots=r['shots']
        baseline=max((s for s in shots if s['timestampMs']<=t0),key=lambda s:s['timestampMs'])
        base=rgb(folder/f"frame-{index}-{baseline['index']}.png")
        total=len(base)//3
        former=base
        frames=[]
        for s in shots:
            if s['timestampMs']<=t0:
                continue
            filename=folder/f"frame-{index}-{s['index']}.png"
            assert hashlib.sha256(filename.read_bytes()).hexdigest()==s['sha256']
            current=rgb(filename)
            frames.append({'ms':round(s['timestampMs']-t0,2), 'changedFromBase':diff(base,current),
                           'changedFromPrevious':diff(former,current),'pngSha256':s['sha256']})
            former=current
        threshold=math.ceil(total*.001)
        visible=[p for p in frames if p['changedFromBase']>=threshold]
        distinct=[p['ms'] for p in frames if p['changedFromPrevious']>=threshold]
        assert visible and distinct,(index,report['gesture'],frames)
        assert equivalent(r['finalView'],r['finalCamera'])
        changed_view=[x for i,x in enumerate(r['rafs']) if (x['view']!=r['initial'] if not i else x['view']!=r['rafs'][i-1]['view'])]
        final_anchor=next(x for x in r['rafs'] if equivalent(x['view'],r['finalCamera']))
        raf=[round(s['t']-t0,2) for s in r['rafs']]
        inputs=[{'ms':round(s['t']-t0,2),'durationMs':round(s['done']-s['t'],2),'camera':s['camera']} for s in r['inputs']]
        results.append({'pass':index+1,'inputs':inputs,'pixels':total,'changedPixelsThreshold':threshold,
                        'baselinePngSha256':baseline['sha256'],'baselineMs':round(baseline['timestampMs']-t0,2),
                        'baselineWhitePixels':sum(min(base[i:i+3])>=250 for i in range(0,len(base),3)),'compositorFrames':frames,
                        'anchorChanges':[{'ms':round(x['t']-t0,2),'view':x['view']} for x in changed_view],
                        'firstChangedImageMs':visible[0]['ms'],'significantImageChanges':len(distinct),
                        'finalViewAnchorMs':round(final_anchor['t']-t0,2),'lastInputDoneMs':round(last,2),
                        'lastSignificantImageChangeMs':distinct[-1],'observationEndMs':raf[-1],
                        'maxRafGapMs':round(max(b-a for a,b in zip([0]+raf,raf)),2),
                        'longerThan100msRafGaps':sum(b-a>100 for a,b in zip([0]+raf,raf)),
                        'unchangedGenerationAndCount':r['unchanged']})
    return {k:report[k] for k in ('init','fixtureSha256','gesture','dpr','browser','revision','errors')} | {
        'idleBeforeZoomMs': report.get('idleBeforeZoomMs', 1200), 'runs': results,
    }


if __name__=='__main__':
    p=argparse.ArgumentParser(description=__doc__)
    p.add_argument('input',type=Path)
    p.add_argument('output',type=Path)
    p.add_argument('--check-first-zoom', action='store_true',
                   help='Check that the first zoom gesture displays intermediate views')
    args=p.parse_args()
    result = analyze(args.input)
    args.output.write_text(json.dumps(result,indent=2)+'\n')
    if args.check_first_zoom:
        assert result['gesture'] == 'zoomOut'
        first = result['runs'][0]
        intermediate_images = [
            capture for capture in first['compositorFrames']
            if 0 < capture['ms'] < first['lastInputDoneMs']
            and capture['changedFromPrevious'] >= first['changedPixelsThreshold']
        ]
        assert len(intermediate_images) >= 2, (
            f"First zoom showed {len(intermediate_images)} intermediate images before the final input"
        )
