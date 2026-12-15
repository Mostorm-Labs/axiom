"""Build the FC08 History test inputs using the independent fixture writer."""

import argparse
import hashlib
import json
from pathlib import Path

from section_c_h03_inputs import ROOT, materialize as materialize_h03, write_once
from fixtures import budget_recipe, key, operation, record
from wire import Writer


CORPUS = ROOT / '.aegis/materialized/FC-08/attempts/v0.3-control-remediation-02/corpus-manifest.json'
# These seed identities come from the FC-08 Section C budget-input receipts at
# 7570a816b. Reconstruct and verify them instead of consuming the old output.
HISTORICAL_H03_SEEDS = {
    65534: (7733066, '1714a0d0e93915632f0430f2c696ca8e6200d5c2c60d95d20aca4a4ab74316da'),
    65535: (7733184, '75fdfbb8c375d68048f0977731b7ff1148ac0d842a78cca2d337d41b0f560748'),
}


def write_verified(path, data, size, sha256):
    if len(data) != size or hashlib.sha256(data).hexdigest() != sha256:
        raise ValueError(f'Section History fixture identity mismatch: {path.name}')
    write_once(path, data)


def materialize(output):
    frozen = output / 'frozen-budgets'
    writer = Writer()
    for count, (size, digest) in HISTORICAL_H03_SEEDS.items():
        objects = [record(100 + i, 'Shape', key=key(i + 1)) for i in range(count)]
        data = writer.encode('Operation', operation({'insert_objects': {'objects': objects}}, 999))
        write_verified(frozen / f'root-children-{count}.seed.pb', data, size, digest)

    rows = json.loads(CORPUS.read_text(encoding='utf-8'))['variants']
    for row in rows:
        case, name = row['variant_id'].split('/', 1)
        if case == 'FC08-H04' and name.startswith('operation-'):
            blobs, _ = budget_recipe(name)
            forward = next(data for label, _, data in blobs if label == 'F')
            expected = next(wire for wire in row['wire'] if wire['label'] == 'F')
            write_verified(frozen / f'{name}.pb', forward, expected['size'], expected['sha256'])

    materialize_h03(output / 'h03-input-overlay-v0.1')


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--output', required=True, type=Path)
    materialize(parser.parse_args().output)
