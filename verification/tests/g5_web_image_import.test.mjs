import assert from 'node:assert/strict';
import {spawnSync} from 'node:child_process';
import {copyFileSync, mkdirSync, mkdtempSync, rmSync, writeFileSync} from 'node:fs';
import {tmpdir} from 'node:os';
import {join} from 'node:path';
import test from 'node:test';

// Replay only the page results. Exercise the actual CLI report, continuation
// and exit status without building a 10k fixture or sleeping for a deadline.
function exercise(t, timeout) {
  const dir = mkdtempSync(join(tmpdir(), 'axiom-image-runner-'));
  t.after(() => rmSync(dir, {recursive: true, force: true}));
  copyFileSync(new URL('../runners/g5/web_image_import.mjs', import.meta.url), join(dir, 'runner.mjs'));
  const stub = join(dir, 'node_modules', 'playwright');
  mkdirSync(stub, {recursive: true});
  const complete = {start: 1, errors: [], timeout: null, samples: [{confirmed: 2}, {confirmed: 4}],
    tail: {pending: 0, generation: '4', presentedGeneration: '4'}};
  const partial = {...complete, timeout, samples: [{confirmed: 2}, {returned: 3, timeout}]};
  writeFileSync(join(stub, 'index.js'), `
    const results = ${JSON.stringify([timeout ? partial : complete, complete])};
    exports.chromium = {launch: () => ({
      version: () => 'fixture', close() {},
      newPage: () => ({on() {}, route() {}, goto() {}, close() {}, evaluate: () => results.shift()})
    })};
  `);
  const result = spawnSync(process.execPath, ['runner.mjs', '.', '1', '2', '2'], {cwd: dir, encoding: 'utf8'});
  assert.ifError(result.error);
  const rows = result.stdout.trim().split(/\r?\n/).map(line => JSON.parse(line));
  assert.equal(rows.length, 2);
  assert.deepEqual(rows[0].samples, timeout ? partial.samples : complete.samples);
  assert.equal(rows[0].completed, timeout ? 1 : 2);
  assert.equal(rows[1].completed, 2);
  assert.deepEqual(rows.map(row => row.limit), [14000, 90000]);
  assert.equal(result.status, timeout ? 1 : 0, result.stderr);
}

for (const timeout of ['case', 'image'])
  test(`${timeout} timeout preserves both reports and fails acceptance`, t => exercise(t, timeout));
test('two complete pages pass acceptance', t => exercise(t, null));
