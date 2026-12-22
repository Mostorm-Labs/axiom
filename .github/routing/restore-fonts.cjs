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

module.exports = async function restore(cwd, sha) {
  const git = (args, input) => execFileSync('git', args, {cwd, input, encoding:'utf8'}).trim()
  if (!/^[0-9a-f]{40}$/.test(sha) || git(['rev-parse', 'HEAD']) !== sha) throw Error('Unexpected revision')
  await Promise.all(fonts.map(async file => {
    const expected = git(['rev-parse', sha + ':' + file])
    const bytes = await download('https://raw.githubusercontent.com/Mostorm-Labs/axiom/' + sha + '/' + file)
    if (git(['hash-object', '-w', '--stdin'], bytes) !== expected) throw Error('Unexpected font ' + file)
    console.log('Verified ' + file + ' at ' + expected)
  }))
  git(['sparse-checkout', 'add', ...fonts.map(file => '/' + file)])
  for (const file of fonts) {
    if (git(['hash-object', file]) !== git(['rev-parse', sha + ':' + file])) throw Error('Wrong materialized font')
  }
}
