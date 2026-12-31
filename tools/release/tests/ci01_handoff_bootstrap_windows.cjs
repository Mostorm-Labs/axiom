// Hosted Windows only: all files are synthetic and live under the supplied fixture parent.
const assert = require('node:assert/strict')
const fs = require('node:fs')
const path = require('node:path')
const cp = require('node:child_process')
const {execute} = require('../../../.github/desktop/handoff-bootstrap.cjs')
const root = path.resolve(__dirname, '../../..')
const blob = cp.execFileSync('git',['rev-parse','HEAD:.github/desktop/windows-private.ps1'],{cwd:root,encoding:'utf8'}).trim()
assert.equal(blob,'918600d193699acdf2e419c02a6fa5aef926c59b')
const original = fs.readFileSync(path.join(root,'.github/desktop/windows-private.ps1'),'utf8')
const probe = fs.readFileSync(path.join(root,'.github/desktop/handoff-probe.py'),'utf8')
const env = {SystemRoot:process.env.SystemRoot, RUNNER_TEMP:process.env.AXIOM_SYNTHETIC_PARENT,
  TEMP:process.env.TEMP, TMP:process.env.TMP, GITHUB_RUN_ID:'42'}
const result = execute(env, original, probe)
console.log('classification=' + JSON.stringify(result))
assert.equal(result.bootstrap,'ok')
assert.equal(result.bootstrap_cleanup,'removed')
assert.equal(result.probe.cleanup,'removed')
for (const name of ['sdk','sdk_call','delivery','delivery_call','existing','existing_call']) assert.equal(result.probe[name],'ok')
