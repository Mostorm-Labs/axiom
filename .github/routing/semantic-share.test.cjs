const test = require('node:test')
const assert = require('node:assert/strict')
const {readFileSync} = require('node:fs')
const {join} = require('node:path')

const workflow = name => readFileSync(join(__dirname, '../workflows/' + name + '.yml'), 'utf8')
const matrix = workflow('semantic-sdk-consumer-validation').split('\n  native:\n')[1]
  .match(/include: \$\{\{ (fromJSON\(.+\)) \}\}/)[1]
const evaluate = new Function('inputs', 'github', 'format', 'fromJSON', 'return ' + matrix)
const github = {run_id: '37', run_attempt: '2', sha: 'a'.repeat(40)}
const receipt = '37:2:' + github.sha

test('Linux shares only the successful G1 attempt for this checkout', () => {
  for (const mac of [false, true]) {
    const inputs = {checkout_ref: github.sha, include_macos: mac, linux_proof: receipt}
    const select = changes => evaluate({...inputs, ...changes}, github,
      (pattern, ...values) => pattern.replace(/\{(\d+)\}/g, (_, i) => values[i]), JSON.parse)
    const shared = select({})
    assert.deepEqual(shared.map(row => row.key), [
      'windows-x64-msvc-static', ...(mac ? ['macos-arm64', 'macos-x64'] : [])
    ])
    for (const mismatch of [{linux_proof: ''}, {checkout_ref: 'b'.repeat(40)},
      {linux_proof: '37:1:' + github.sha}, {linux_proof: '38:2:' + github.sha},
      {linux_proof: '37:2:' + 'b'.repeat(40)}]) {
      const [linux, ...rest] = select(mismatch)
      assert.equal(linux.key, 'linux-x86_64')
      assert.deepEqual(rest, shared)
    }
  }
  for (const name of ['pr-gate', 'main-regression']) {
    const job = workflow(name).split('\n  infrastructure:\n')[1].split('\n  release_contract:')[0]
    assert.match(job, /needs: \[[^\]]*semantic\]/)
    assert.match(job, /needs.semantic.result == 'success' && needs.semantic.outputs.linux \|\| ''/)
  }
})
