const test = require('node:test')
const assert = require('node:assert/strict')
const yaml = require('node:fs').readFileSync(require.resolve('../workflows/windows-workroot-tests.yml'),'utf8')
const AsyncFunction = Object.getPrototypeOf(async function(){}).constructor
const select = new AsyncFunction('github','context','core',yaml.split('          script: |\n')[1].split('\n  isolated-windows:')[0])

test('workspace and packet checks follow their own paths, including renames', async () => {
  const root = 'tools/release/windows_work_root.py'
  const packet = 'tools/release/tests/windows_interop.py'
  async function route(names, count=names.length, stale=false, draft=false) {
    const pr = {head:{sha:'head'},base:{sha:'base'},changed_files:count,number:1}
    const result = {}
    await select({paginate:async()=>names.map(([filename,previous_filename])=>({filename,previous_filename})),
      rest:{pulls:{get:async()=>({data:stale?{...pr,head:{sha:'changed'}}:{...pr,draft}})}}},
      {payload:{pull_request:pr}}, {setOutput:(k,v)=>{result[k]=v}})
    return [result.workspace,result.interop]
  }
  for (const [path,expected] of [[root,[true,false]],[packet,[false,true]],
    ['.github/desktop/windows-tools.ps1',[true,true]],['.github/desktop/example.ps1',[true,false]],
    ['tools/release/tests/unsigned-probe-shell.ps1',[true,false]],['tools/release/local_delivery.py',[true,true]],
    ['.github/workflows/windows-workroot-tests.yml',[true,true]],['.github/routing/windows-wheels.txt',[false,true]]]) {
    assert.deepEqual(await route([[path]]),expected)
    assert.deepEqual(await route([['unrelated',path]]),expected)
  }
  assert.deepEqual(await route([[root],[packet]]),[true,true])
  assert.deepEqual(await route([[root]],2),[true,true])
  assert.deepEqual(await route([[packet]],1,true),[true,true])
  assert.deepEqual(await route([[packet]],1,false,true),[undefined,undefined])
  const guard = yaml.match(/  paths:\n    if: (.+)/)[1]
  const admitted = new Function('github','return '+guard)
  for (const draft of [true,false]) assert.equal(admitted({event:{pull_request:{draft}}}), !draft)
  assert.match(yaml,/types: \[opened, synchronize, reopened, ready_for_review\]/)
  assert.match(yaml,/isolated-windows:\n    needs: paths\n    if: needs.paths.outputs.workspace == 'true'/)
  assert.match(yaml,/fixture:\n    needs: paths\n    if: needs.paths.outputs.interop == 'true'/)
  assert.match(yaml,/windows:\n    needs: fixture/)
  assert.match(yaml,/linux:\n    needs: windows/)
  assert.doesNotMatch(yaml,/self-hosted|secrets\.|: write/)
})
