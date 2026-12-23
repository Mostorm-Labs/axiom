"""Check the independently authored FC08 runtime subset before test discovery."""
import hashlib
import json
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
FIXTURES = 'tests/fc08/fixtures/'
PINS = {
    FIXTURES + 'descriptor.pb': '9d77afed2f42678b8836e26673707301ca84f431657b79966259d00fe5d33477',
    FIXTURES + 'corpus-manifest.json': '39a2e429e18ef1d23cec180caaf0fe561484abfdc82ebad23992f340624e6f9a',
    FIXTURES + 'input-overlay.json': 'ca6524c1ecccf43e85d7b1bb782de0e10854691b254832a91bc7eb37f854a41f',
    FIXTURES + 'field-table.json': 'fc83e08b16c5a97b53ef1e93111e41c52a480222ce8006139c5ac9b4ed76e052',
    'tests/fc08/corpus/wire/section-record.pb': '75b9a5ded3dcb9f24ad0db4c1f32b51eef74335f413852a48f1103b88ae9920a',
}


def check(root=ROOT):
    def verified(name, digest):
        path = root / name
        if path.is_symlink() or not path.is_file() or not path.resolve().is_relative_to(root):
            raise ValueError(f'FC08 missing or unsafe input: {name}')
        data = path.read_bytes()
        if hashlib.sha256(data).hexdigest() != digest:
            raise ValueError(f'FC08 SHA256 mismatch: {name}')
        return data

    pins = {name: verified(name, digest) for name, digest in PINS.items()}
    rows = json.loads(pins[FIXTURES + 'corpus-manifest.json'])['variants']
    ids = {row['variant_id'] for row in rows}
    if len(rows) != 138 or len(ids) != 138 or sum(v.startswith('FC08-W02/') for v in ids) != 41:
        raise ValueError('FC08 expected 138 distinct variants including 41 W02 cases')
    for row in rows:
        if not row['variant_id'].startswith(row['case_id'] + '/'):
            raise ValueError('FC08 variant ID mismatch: ' + row['variant_id'])
        for ref in [row['input'], row['expected'], *row['wire']]:
            if ref.get('path'):  # H03/H04 generated wire is checked during materialization.
                verified(ref['path'], ref['sha256'])
    overlay = json.loads(pins[FIXTURES + 'input-overlay.json'])
    for row in overlay['variants']:
        for ref in (row['original_input'], row['expected']):
            verified(ref['path'], ref['sha256'])


if __name__ == '__main__':
    check()
