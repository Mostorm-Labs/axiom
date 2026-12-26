// One exact, HTTPS-only PUT of the signed original. No npm argument or project resolution.
const { createRequire } = require('node:module')
const { readFileSync } = require('node:fs')
const { createHash } = require('node:crypto')
const { Agent } = require('node:https')
const { isAbsolute } = require('node:path')

const registry = 'https://npm.nearhub.cc/'
const scope = /^@mostorm\/axiom-(protocol|react-native(?:-(?:ios|android|macos|windows))?)$/

class OnlyPut extends Agent {
  constructor(name) {
    super()
    if (!scope.test(name)) throw Error('Wrong coordinate')
    this.target = '/' + name.replace('/', '%2f')
  }

  addRequest(req, options) {
    if (this.used || options.host !== 'npm.nearhub.cc' || String(options.port) !== '443' ||
        options.rejectUnauthorized === false || req.method !== 'PUT' || req.path !== this.target)
      throw Error('Unexpected registry request')
    this.used = true
    super.addRequest(req, options)
  }
}

async function upload(cli, file, name, expected) {
  const npm = createRequire(cli)
  const manifest = JSON.parse(readFileSync(0, 'utf8'))
  const data = readFileSync(file)
  const agent = new OnlyPut(name)
  if (!isAbsolute(file) || manifest.name !== name || manifest.version !== '2.10.8' ||
      manifest.buildNumber !== 241 || manifest.private !== false || manifest.scripts ||
      manifest.publishConfig?.access !== 'restricted' || manifest.publishConfig.tag !== 'latest' ||
      manifest.publishConfig.registry !== registry || !process.env.NODE_AUTH_TOKEN ||
      createHash('sha256').update(data).digest('hex') !== expected)
    throw Error('Wrong artifact')
  const result = await npm('libnpmpublish').publish(manifest, data, {
    registry, '@mostorm:registry': registry, '//npm.nearhub.cc/:_authToken': process.env.NODE_AUTH_TOKEN,
    access: 'restricted', defaultTag: 'latest', cache: null, agent, strictSSL: true,
    retry: { retries: 0 }, timeout: 210000, npmVersion: npm('../package.json').version
  })
  if (!agent.used || ![200, 201].includes(result.status)) throw Error('Unconfirmed write')
}

if (require.main === module) upload(...process.argv.slice(2)).catch(() => { process.exitCode = 1 })
module.exports = { OnlyPut }
