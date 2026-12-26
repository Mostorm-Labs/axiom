// One fresh scenario per process. The Python entry runs both, including on TS failure.
import assert from 'node:assert/strict';
import {spawnSync} from 'node:child_process';
import {createHash} from 'node:crypto';
import {mkdirSync, readFileSync, readdirSync, realpathSync, writeFileSync} from 'node:fs';
import path from 'node:path';
import {fileURLToPath, pathToFileURL} from 'node:url';

const [mode, referenceHash] = process.argv.slice(2);
assert(process.platform === 'win32' && ['ts-read', 'reopen'].includes(mode));
const run = realpathSync(process.cwd()), root = path.dirname(run);
const modules = path.join(root, 'npm/node_modules');
const mcp = path.join(modules, '@mostorm/axiom-mcp');
assert.equal(realpathSync(mcp), mcp);
const clientDir = path.join(modules, '@modelcontextprotocol/sdk/dist/esm/client');
const {Client} = await import(pathToFileURL(path.join(clientDir, 'index.js')));
const {StdioClientTransport, getDefaultEnvironment} = await import(pathToFileURL(path.join(clientDir, 'stdio.js')));
const executable = path.join(root, 'cli/bin/axiom.exe');
const relay = fileURLToPath(new URL('../w13-native-mcp/drop-response.mjs', import.meta.url));
const directory = path.join(run, mode);
mkdirSync(directory); // Never resume an old write, even after a timeout.
const source = path.join(directory, 'source.axiom.json'), saved = path.join(directory, 'saved.axiom.json');
const fixture = readFileSync(path.join(run, 'scene.json')), expected = JSON.parse(fixture);
const hash = bytes => createHash('sha256').update(bytes).digest('hex');
const result = {mode, node: process.version, sourceSha256: hash(fixture), passed: false};
writeFileSync(source, fixture, {flag: 'wx'});

function python(args, input) {
  const p = spawnSync('python.exe', ['-I', '-S', '-B', '-X', 'utf8', ...args], {
    input, encoding: 'utf8', env: getDefaultEnvironment(), windowsHide: true
  });
  if (p.error) throw p.error;
  return p;
}

function checkInterpreter() {
  const p = python(['-c', 'import json,os,sys;print(json.dumps([sys.executable,sys.version.split()[0],' +
    '[n for n in ("O_DIRECTORY","O_NOFOLLOW","O_NONBLOCK") if not hasattr(os,n)],os.open in os.supports_dir_fd]))']);
  assert.equal(p.status, 0);
  const [actual, version, missing, dirFd] = JSON.parse(p.stdout);
  const matches = realpathSync(actual) === realpathSync(path.join(root, 'python/Scripts/python.exe'));
  result.python3 = {version, missing, dirFd, matches};
  assert(matches, 'unexpected CPython on the MCP PATH');
}

// A read-only helper diagnostic distinguishes a missing executable from a POSIX flag failure.
function diagnose(target) {
  const helper = path.join(mcp, 'dist/files.py');
  const name = path.basename(target);
  const stamp = python([helper], JSON.stringify({op: 'identify', directory, name}));
  assert.equal(stamp.status, 0, stamp.stderr);
  const {dev, ino} = JSON.parse(stamp.stdout);
  assert.match(dev, /^[0-9a-f]{16}$/);
  assert.match(ino, /^[0-9a-f]{32}$/);
  const request = JSON.stringify({op: 'read', directory, name, dev, ino});
  const p = python([helper], request);
  result.helper = {exit: p.status, error: p.stderr.trim()};
  if (p.status === 0) {
    const text = JSON.parse(p.stdout).text;
    assert.deepEqual(Buffer.from(text), readFileSync(target));
    assert.deepEqual(JSON.parse(text), expected);
    return;
  }
  const observer = [
    'import runpy,sys',
    'def observe(frame,event,args):',
    '    if event=="exception" and frame.f_code.co_filename==sys.argv[1] and args[0] is AttributeError:',
    '        print(frame.f_lineno,args[0].__name__,args[1])',
    '    return observe',
    'sys.settrace(observe)',
    'runpy.run_path(sys.argv[1],run_name="__main__")'
  ].join('\n');
  const traced = python(['-c', observer, helper], request);
  if (traced.status !== 0) result.helper.attributeError = traced.stdout.trim();
}

function exited(pid) {
  assert(Number.isInteger(pid) && pid > 0);
  try { process.kill(pid, 0); return false; }
  catch (e) { if (e.code === 'ESRCH') return true; throw e; }
}

// Only the newly installed executable is in scope. Report no ambient process paths.
function writers() {
  const command = [
    '[Console]::OutputEncoding = [Text.UTF8Encoding]::new($false)',
    '$items = @(Get-Process -Name axiom -ErrorAction SilentlyContinue | Where-Object Path -eq $env:W14_EXE)',
    'foreach ($p in $items) {',
    '  $dll = ($p.Modules | Where-Object ModuleName -eq "axiom.dll").FileName',
    '  [pscustomobject]@{pid=$p.Id;dll=$dll} | ConvertTo-Json -Compress',
    '}'
  ].join('\n');
  const p = spawnSync('powershell.exe', ['-NoProfile', '-NonInteractive', '-Command', command], {
    env: {...getDefaultEnvironment(), W14_EXE: executable}, encoding: 'utf8', windowsHide: true
  });
  assert.equal(p.status, 0, p.stderr);
  return p.stdout.trim() ? p.stdout.trim().split(/\r?\n/).map(s => JSON.parse(s)) : [];
}

async function session(label, args, body) {
  const client = new Client({name: 'w14-windows', version: '1'});
  const transport = new StdioClientTransport({command: process.execPath, args, cwd: run, stderr: 'inherit'});
  const info = result[label] = {};
  try {
    await client.connect(transport);
    info.pid = transport.pid;
    info.server = client.getServerVersion();
    info.tools = (await client.listTools()).tools.map(tool => tool.name).sort();
    await body((name, input = {}, options) => client.callTool({name, arguments: input}, undefined, options));
  } finally {
    await client.close();
    if (info.pid) {
      info.exited = exited(info.pid);
      assert(info.exited, label + ' still running');
    }
  }
}

async function publishOnce() {
  const log = path.join(directory, 'relay.log');
  assert.deepEqual(writers(), []);
  const args = [relay, log, executable, 'mcp', '--directory', directory,
    '--target', path.basename(source), '--output', path.basename(saved)];
  const value = reply => { assert(!reply.isError, reply.content[0].text); return JSON.parse(reply.content[0].text); };
  await session('relay', args, async call => {
    const active = writers();
    assert.equal(active.length, 1);
    const {pid, dll} = active[0];
    result.writer = {pid, matchingDll: realpathSync(dll) === path.join(root, 'cli/bin/axiom.dll')};
    assert(result.writer.matchingDll && !exited(pid));
    const opened = value(await call('open_board'));
    assert.deepEqual(opened.scene, expected);
    const before = expected.objects[0], after = structuredClone(before);
    after.transform[4] += 7;
    const changed = value(await call('patch_board', {revision: opened.revision, changes: [{action: 'update', before, after}]}));
    expected.objects[0] = after;
    result.outcome = 'unknown';
    try { await call('save_as', {revision: changed.revision}, {timeout: 1500}); }
    catch (e) { result.timeout = e.code; }
    // No further mutation. Read back even on an unexpected transport error.
    const draft = value(await call('query_draft'));
    const bytes = readFileSync(saved);
    result.relay.events = readFileSync(log, 'utf8').trimEnd().split('\n');
    result.savedSha256 = hash(bytes);
    assert.equal(result.timeout, -32001);
    assert.deepEqual(result.relay.events, ['forwarded save', 'dropped save response']);
    assert.equal(draft.revision, changed.revision);
    assert.deepEqual(draft.scene, expected);
    assert.deepEqual(readFileSync(source), fixture);
    assert.deepEqual(JSON.parse(bytes), expected);
    if (referenceHash) assert.equal(result.savedSha256, referenceHash);
    result.outcome = 'draft, revision, source and published file verified';
  });
  result.writer.exited = exited(result.writer.pid);
  result.remainingWriters = writers().length;
  assert(result.writer.exited && result.relay.exited && result.remainingWriters === 0);
  assert.equal(hash(readFileSync(saved)), result.savedSha256);
}

async function readOnly(target) {
  const files = readdirSync(directory).sort(), original = readFileSync(target);
  const args = [path.join(mcp, 'dist/server.js'), '--directory', directory, '--target', path.basename(target)];
  try {
    await session('ts', args, async call => {
      assert.equal(result.ts.server.version, JSON.parse(readFileSync(path.join(mcp, 'package.json'))).version);
      let revision;
      for (const name of ['open_board', 'query_board']) {
        assert(result.ts.tools.includes(name));
        const reply = await call(name);
        result.ts[name] = reply.isError ? reply.content[0].text : 'ok';
        if (!reply.isError) {
          const data = JSON.parse(reply.content[0].text);
          assert.deepEqual(name === 'open_board' ? data.scene : data, expected);
          if (name === 'open_board') {
            assert.equal(data.sourceVersion, hash(original));
            assert(typeof data.revision === 'string' && data.revision.length);
            revision = data.revision;
          }
        }
      }
      if (revision) {
        const draft = await call('query_draft');
        assert(!draft.isError);
        assert.deepEqual(JSON.parse(draft.content[0].text), {scene: expected, revision});
        const checked = await call('check_source', {sourceVersion: hash(original)});
        assert(!checked.isError);
        assert.deepEqual(JSON.parse(checked.content[0].text), {matches: true, sourceVersion: hash(original)});
        result.ts.revisionMatched = true;
        result.ts.sourceVersion = hash(original);
      }
    });
    diagnose(target);
  } finally {
    assert.deepEqual(readdirSync(directory).sort(), files);
    assert.deepEqual(readFileSync(source), fixture);
    assert.deepEqual(readFileSync(target), original);
    result.unchanged = true;
  }
  return result.ts.open_board === 'ok' && result.ts.query_board === 'ok'
    && result.ts.revisionMatched === true && result.helper.exit === 0;
}

try {
  checkInterpreter();
  if (mode === 'reopen') await publishOnce();
  result.passed = await readOnly(mode === 'reopen' ? saved : source);
} catch (error) {
  result.error = error.code || error.name;
  console.error(error);
} finally {
  console.log(JSON.stringify(result));
}
if (!result.passed) process.exitCode = 1;
