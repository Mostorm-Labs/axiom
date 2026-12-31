import assert from 'node:assert/strict';
import {readFileSync} from 'node:fs';
import { SDK_VERSION, AxiomError, createRuntime } from '../../sdk/web/axiom.mjs';
const build=JSON.parse(readFileSync(new URL('../../sdk/version.json',import.meta.url),'utf8'));
assert.equal(SDK_VERSION, build.version+'.'+(build.buildNumber??0));
const error = new AxiomError('STALE_TARGET', 'refresh and retry', {state: 4});
assert.equal(error.code, 'STALE_TARGET');
assert.equal(error.details.state, 4);
await assert.rejects(createRuntime(), error=>error instanceof AxiomError && error.code==='UNSUPPORTED_ENVIRONMENT');
for (const interactionMode of [null, '', 'READ', 0, false, {}])
  await assert.rejects(createRuntime({interactionMode}), error=>error instanceof AxiomError && error.code==='INVALID_ARGUMENT');
console.log('JS SDK public error contract PASS');
