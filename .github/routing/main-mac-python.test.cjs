const assert = require('node:assert/strict')
const {spawnSync} = require('node:child_process')
const fs = require('node:fs')
const path = require('node:path')
const test = require('node:test')
const selectPython = require('./main-mac-python.cjs')

const official = '/Library/Frameworks/Python.framework/Versions/3.12/bin/python3'
const brew = '/opt/homebrew/opt/python@3.12/bin/python3.12'
const cellar = '/opt/homebrew/Cellar/python@3.12/3.12.12_1/Frameworks/Python.framework/Versions/3.12/bin/python3.12'
const both = {[official]:official+'.12', [brew]:cellar}
function machine(paths) {
  return {
    realpathSync(file) {
      if (!Object.hasOwn(paths,file)) throw Object.assign(Error('missing'),{code:'ENOENT'})
      return paths[file]
    },
    accessSync(file, mode) { assert.equal(mode,fs.constants.X_OK) }
  }
}

test('prefer the official interpreter, resolve Homebrew only when absent, ignore PATH', () => {
  for (const [paths,expected] of [[both,official+'.12'],[{[brew]:cellar},cellar]]) {
    const result = selectPython(machine(paths),(file,args,options)=>{
      assert.equal(file,expected)
      assert.deepEqual(args.slice(0,4),['-I','-B','-S','-c'])
      assert.deepEqual(options.env,{PATH:'/usr/bin:/bin:/usr/sbin:/sbin'})
      return {status:0,stdout:'3.12.12\n'}
    })
    assert.equal(result.executable,expected)
  }
  assert.throws(()=>selectPython(machine({}),assert.fail),/Python 3.12 missing/)
  assert.throws(()=>selectPython(machine({[brew]:'/work/bin/python3.12'}),assert.fail),/outside/)
})

test('reject broken installations before staging without leaking output or trying another Python', () => {
  for (const [status,message] of [[11,'CPython 3.12'],[12,'macOS arm64'],[13,'cert.pem'],
    [20,'ssl'],[21,'venv'],[22,'ensurepip'],[23,'zlib'],[null,'startup'],[0,'startup']]) {
    const calls = []
    assert.throws(()=>selectPython(machine(both),file=>{
      calls.push(file)
      return {status,stdout:'3.13.1',stderr:'sensitive runner details'}
    }),error => error.message.includes(message) && !error.message.includes('sensitive'))
    assert.deepEqual(calls,[official+'.12'])
  }
})

test('execute the Python probe with a simulated incorrect version and missing modules', () => {
  for (const name of ['version','ssl','venv','ensurepip','zlib']) {
    const fail = (file,args,options) => {
      // Only exercise import failures. The hosted Linux test runner needs no Mac installation.
      const setup = `import sys, platform
sys.version_info = (3, ${name === 'version' ? 13 : 12}, 0)
sys.platform = "darwin"
platform.machine = lambda: "arm64"
for module in ["ssl", "venv", "ensurepip", "zlib"]:
    sys.modules[module] = None if module == "${name}" else object()
`
      return spawnSync('/usr/bin/python3',[...args.slice(0,-1),setup + args.at(-1)],options)
    }
    assert.throws(()=>selectPython(machine(both),fail),
      name === 'version' ? /expected CPython 3\.12/ : new RegExp('cannot import '+name))
  }
})

test('reuse one preflight output for both input steps and both venv bootstraps', () => {
  const workflow = fs.readFileSync(path.join(__dirname,'../workflows/main-local-mac.yml'),'utf8')
  const tools = fs.readFileSync(path.join(__dirname,'mac-tools.sh'),'utf8')
  assert.ok(workflow.indexOf('id: python') > workflow.indexOf('id: identity'))
  assert.ok(workflow.indexOf('id: python') < workflow.indexOf('Stage private Web inputs'))
  assert.equal(workflow.match(/AXIOM_MAIN_PYTHON: \$\{\{ steps.python.outputs.executable \}\}/g).length,3)
  assert.match(workflow,/Stage locked iOS inputs[\s\S]*env: \*stage-inputs/)
  const commands = [...workflow.matchAll(/"\$AXIOM_MAIN_PYTHON" (.+) tools\/release\/stage_locked_assets.py /g)]
  assert.equal(commands.length,2)
  assert.equal(commands[0][1],commands[1][1])
  // With no targets the native branch imports its sibling module without downloading any assets.
  const check = spawnSync('/usr/bin/python3',[...commands[1][1].split(' '),'tools/release/stage_locked_assets.py','--native'],
    {cwd:path.join(__dirname,'../..'),encoding:'utf8'})
  assert.equal(check.status,0,check.stderr)
  assert.match(tools,/main-local-mac\.yml@refs\/heads\/main[\s\S]*bootstrap_python=\("\$\{AXIOM_MAIN_PYTHON:\?/)
  assert.ok(tools.includes('node_archive=$("${bootstrap_python[@]}" -c'))
  assert.ok(tools.includes('"${bootstrap_python[@]}" -m venv "$root/v"'))
  assert.ok(tools.includes('export PATH="$root/v/bin:$PWD/.deps/node/bin:$PATH"'))
})
