// Credential-free, per-run Python bootstrap for the CI-01 handoff probe.
const fs = require('node:fs')
const path = require('node:path')
const crypto = require('node:crypto')
const cp = require('node:child_process')

const DIGEST = '0eb85c2dfccccf1b17352de4c397f69194035b7d37149eacc16f1147d93de3b8'
const URL = 'https://api.nuget.org/v3-flatcontainer/python/3.12.10/python.3.12.10.nupkg'
const CLEANUP = `
$ErrorActionPreference = 'Stop'
function Remove-Owned($item) {
  if ($item.Attributes -band [IO.FileAttributes]::ReparsePoint) { throw 'unsafe' }
  if ($item.PSIsContainer) {
    foreach ($child in (Get-ChildItem -Force -LiteralPath $item.FullName)) { Remove-Owned $child }
    [IO.Directory]::Delete($item.FullName, $false)
  } else { [IO.File]::Delete($item.FullName) }
}
$p = $env:AXIOM_PRIVATE_DIRECTORY
if (!(Test-Path -LiteralPath $p)) { exit 1 }
Remove-Owned (Get-Item -Force -LiteralPath $p)
if (Test-Path -LiteralPath $p) { exit 1 }
`

function realOperations(env, original, probe) {
  const system = env.SystemRoot
  const shell = path.join(system, 'System32', 'WindowsPowerShell', 'v1.0', 'powershell.exe')
  const curl = path.join(system, 'System32', 'curl.exe')
  const tar = path.join(system, 'System32', 'tar.exe')
  const base = {SystemRoot:system, TEMP:env.TEMP, TMP:env.TMP}
  function run(exe, args, extra = {}, input, timeout = 180000) {
    const result = cp.spawnSync(exe, args, {env:{...base,...extra}, input, encoding:'utf8', timeout,
      windowsHide:true, maxBuffer:1024*1024})
    return result.status === 0 ? result : null
  }
  function powershell(script, target, temp) {
    const encoded = Buffer.from(script, 'utf16le').toString('base64')
    return run(shell, ['-NoProfile','-NonInteractive','-EncodedCommand',encoded],
      {AXIOM_PRIVATE_DIRECTORY:target, TEMP:temp, TMP:temp}, undefined, 45000)
  }
  return {
    exists:p => fs.existsSync(p) || (() => { try { fs.lstatSync(p); return true } catch (e) { if (e.code === 'ENOENT') return false; throw e } })(),
    create:(root,temp) => !!powershell(original,root,temp),
    mkdir:p => fs.mkdirSync(p),
    download:(archive,temp) => !!run(curl,['-q','-fsSL','--proto','=https','--proto-redir','=https',
      '--retry','4','--retry-all-errors','--max-time','120','--max-filesize','100000000',URL,'-o',archive],
      {TEMP:temp,TMP:temp}),
    digest:p => crypto.createHash('sha256').update(fs.readFileSync(p)).digest('hex'),
    extract:(archive,root,temp) => !!run(tar,['-xf',archive,'-C',root,'tools'],{TEMP:temp,TMP:temp}),
    regular:p => { try { const s=fs.lstatSync(p); return s.isFile() && !s.isSymbolicLink() } catch { return false } },
    safeDirectory:p => { try { const s=fs.lstatSync(p); return s.isDirectory() && !s.isSymbolicLink() } catch { return false } },
    venv:(python,venv,temp) => !!run(python,['-I','-m','venv',venv],{TEMP:temp,TMP:temp}),
    version:(python,temp) => !!run(python,['-I','-B','-c',
      'import sys; raise SystemExit(0 if sys.version_info[:3] == (3,12,10) else 1)'],{TEMP:temp,TMP:temp},undefined,15000),
    probe:(python,root,runId,temp) => cp.spawnSync(python,['-I','-B','-c',probe],
      {env:{...base,RUNNER_TEMP:env.RUNNER_TEMP,GITHUB_RUN_ID:runId,TEMP:temp,TMP:temp},
       input:original,encoding:'utf8',timeout:600000,windowsHide:true,maxBuffer:1024*1024}),
    remove:(root,temp) => !!powershell(original,root,temp) && !!powershell(CLEANUP,root,temp)
  }
}

function execute(env, original, probe, injected) {
  if (!env || !/^[1-9][0-9]*$/.test(env.GITHUB_RUN_ID || '') || !path.isAbsolute(env.RUNNER_TEMP || '') ||
      !path.isAbsolute(env.SystemRoot || '') || typeof original !== 'string' || !original ||
      typeof probe !== 'string' || !probe) return {bootstrap:'context_error', bootstrap_cleanup:'not_created', probe_started:false}
  const root = path.join(env.RUNNER_TEMP, 'axiom-probe-python-' + env.GITHUB_RUN_ID)
  const temp = path.join(root, 'tmp'), archive = path.join(root, 'python.nupkg')
  const python = path.join(root, 'tools', 'python.exe'), venv = path.join(root, 'v')
  const selected = path.join(venv, 'Scripts', 'python.exe')
  const ops = injected || realOperations(env, original, probe)
  let owned = false, result = {bootstrap:'unexpected', bootstrap_cleanup:'not_created', probe_started:false}
  try {
    if (ops.exists(root)) { result.bootstrap = 'preexisting'; return result }
    if (!ops.create(root, env.RUNNER_TEMP)) { result.bootstrap = 'directory_failed'; return result }
    owned = true
    ops.mkdir(temp)
    if (!ops.download(archive,temp)) { result.bootstrap='download_failed'; return result }
    if (!ops.regular(archive) || ops.digest(archive) !== DIGEST) { result.bootstrap='digest_mismatch'; return result }
    if (!ops.extract(archive,root,temp)) { result.bootstrap='extract_failed'; return result }
    if (!ops.safeDirectory(path.join(root,'tools')) || !ops.regular(python)) { result.bootstrap='python_missing'; return result }
    if (!ops.version(python,temp)) { result.bootstrap='python_version'; return result }
    if (!ops.venv(python,venv,temp)) { result.bootstrap='venv_failed'; return result }
    if (!ops.safeDirectory(venv) || !ops.safeDirectory(path.join(venv,'Scripts')) ||
        !ops.regular(selected) || !ops.version(selected,temp)) { result.bootstrap='venv_invalid'; return result }
    result.probe_started = true
    const child = ops.probe(selected,root,env.GITHUB_RUN_ID,temp)
    if (!child || typeof child.stdout !== 'string') { result.bootstrap='probe_failed'; return result }
    try { result.probe = JSON.parse(child.stdout) } catch { result.bootstrap='probe_invalid'; return result }
    result.bootstrap = child.status === 0 ? 'ok' : 'probe_failed'
    return result
  } catch {
    result.bootstrap = 'unexpected'
    return result
  } finally {
    try {
      if (owned) result.bootstrap_cleanup = ops.remove(root,env.RUNNER_TEMP) && !ops.exists(root) ? 'removed' : 'failed'
      else if (result.bootstrap !== 'preexisting' && ops.exists(root)) result.bootstrap_cleanup = 'failed'
    } catch { result.bootstrap_cleanup = 'failed' }
  }
}

module.exports = {execute, realOperations, DIGEST, URL}
