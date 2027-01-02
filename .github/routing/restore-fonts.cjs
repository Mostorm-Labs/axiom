// Keep large public Demo fonts out of the non-resumable Git pack. Restore only
// the blobs named by the reviewed commit. No credentials go to the raw host.
const {execFileSync} = require('node:child_process')
const {setTimeout: sleep} = require('node:timers/promises')

const fonts = [
  'assets/fonts/imported/Xiaolai/Xiaolai-Regular.ttf',
  'assets/fonts/noto-sans-cjk-sc/NotoSansCJKsc-Regular.otf',
]

async function download(url) {
  const parts = []
  let start = 0
  let size
  do {
    const end = start + 1024 * 1024 - 1
    for (let attempt = 1; ; attempt++) {
      try {
        const response = await fetch(url, {headers: {Range: 'bytes=' + start + '-' + end},
          signal: AbortSignal.timeout(90000), redirect: 'error'})
        const range = /^bytes (\d+)-(\d+)\/(\d+)$/.exec(response.headers.get('content-range'))
        if (response.status !== 206 || !range || Number(range[1]) !== start ||
            Number(range[2]) !== Math.min(end, Number(range[3]) - 1) ||
            Number(range[3]) > 64 * 1024 * 1024 || (size && size !== Number(range[3]))) {
          await response.body?.cancel()
          throw Error('Unexpected font range or HTTP status ' + response.status)
        }
        const bytes = Buffer.from(await response.arrayBuffer())
        if (!bytes.length || bytes.length !== Number(range[2]) - start + 1) throw Error('Short font range')
        parts.push(bytes)
        start += bytes.length
        size = Number(range[3])
        break
      } catch (err) {
        if (attempt === 5) throw err
        await sleep(2000 * attempt)
      }
    }
  } while (start < size)
  return Buffer.concat(parts)
}

// The Windows network intermittently resets connections to the raw host.
// Prefer the authenticated read-only Git database API, then ask Git for
// just this public blob. Never retry a successful transfer with a bad hash.
async function windowsBlob(cwd, oid, github) {
  for (let round = 1; round <= 3; ++round) {
    try {
      const result = await github.request('GET /repos/{owner}/{repo}/git/blobs/{file_sha}', {
        owner: 'Mostorm-Labs', repo: 'axiom', file_sha: oid,
        headers: {accept: 'application/vnd.github.raw+json'},
        request: {signal: AbortSignal.timeout(240000), redirect: 'error'},
      })
      return Buffer.from(result.data)
    } catch {
      console.log('GitHub blob download interrupted, trying Git for ' + oid)
    }
    try {
      const options = {cwd, timeout: 240000, stdio: ['ignore', 'pipe', 'ignore'],
        env: {...process.env, GIT_TERMINAL_PROMPT: '0'}, maxBuffer: 64 * 1024 * 1024}
      execFileSync('git', ['-c', 'credential.helper=', '-c', 'core.askPass=', '-c', 'http.extraHeader=',
        '-c', 'http.version=HTTP/1.1', 'fetch', '--quiet', '--no-tags', '--no-write-fetch-head',
        '--depth=1', 'https://github.com/Mostorm-Labs/axiom.git', oid], options)
      return execFileSync('git', ['cat-file', 'blob', oid], options)
    } catch {
      console.log('Git blob transfer interrupted on attempt ' + round)
    }
  }
  throw Error('Cannot retrieve reviewed Git blob ' + oid)
}

function macFontCache(env = process.env, platform = process.platform) {
  const ci03 = env.RUNNER_NAME === 'mac-ci-arm64-03-Gin' && env.RUNNER_ENVIRONMENT === 'self-hosted' &&
    env.RUNNER_OS === 'macOS' && env.RUNNER_ARCH === 'ARM64' &&
    (env.GITHUB_JOB === 'verify' ? env.AXIOM_MAIN_MAC_ID : env.AXIOM_RELEASE_MAC_ID) === '666'
  if (platform !== 'darwin' || (env.RUNNER_NAME !== 'mac-ci-arm64-02' && !ci03) ||
      env.GITHUB_REPOSITORY !== 'Mostorm-Labs/axiom' ||
      !['push', 'workflow_dispatch'].includes(env.GITHUB_EVENT_NAME)) return
  return require('node:path').join(require('node:os').homedir(), 'Library/Caches/axiom-ci-public-v1/fonts')
}

module.exports = async function restore(cwd, sha, windowsApi, cache = macFontCache()) {
  const fs = require('node:fs')
  const path = require('node:path')
  if (cache) {
    fs.mkdirSync(cache, {recursive:true, mode:0o700})
    if (!fs.lstatSync(cache).isDirectory()) throw Error('Unsafe public font cache')
  }
  const git = (args, input) => execFileSync('git', args, {cwd, input, encoding:'utf8'}).trim()
  if (!/^[0-9a-f]{40}$/.test(sha) || git(['rev-parse', 'HEAD']) !== sha) throw Error('Unexpected revision')
  for (const file of fonts) {
    const expected = git(['rev-parse', sha + ':' + file])
    if (!/^[0-9a-f]{40}$/.test(expected)) throw Error('Unexpected Git object')
    const seed = cache && path.join(cache, expected)
    const info = seed && fs.lstatSync(seed, {throwIfNoEntry:false})
    if (info?.isFile() && info.size <= 64 * 1024 * 1024) {
      const local = fs.readFileSync(seed)
      if (git(['hash-object', '--stdin'], local) === expected) {
        git(['hash-object', '-w', '--stdin'], local)
        console.log('Verified cached font ' + file)
        continue
      }
    }
    const bytes = windowsApi ? await windowsBlob(cwd, expected, windowsApi)
      : await download('https://raw.githubusercontent.com/Mostorm-Labs/axiom/' + sha + '/' + file)
    if (git(['hash-object', '-w', '--stdin'], bytes) !== expected) throw Error('Unexpected font ' + file)
    if (seed) {
      const temporary = seed + '.' + require('node:crypto').randomUUID()
      try {
        fs.writeFileSync(temporary, bytes, {flag:'wx', mode:0o600})
        fs.renameSync(temporary, seed)
      } finally {
        fs.rmSync(temporary, {force:true})
      }
    }
    console.log('Verified ' + file + ' at ' + expected)
  }
  git(['sparse-checkout', 'add', ...fonts.map(file => '/' + file)])
  for (const file of fonts) {
    if (git(['hash-object', file]) !== git(['rev-parse', sha + ':' + file])) throw Error('Wrong materialized font')
  }
}

module.exports.macFontCache = macFontCache
