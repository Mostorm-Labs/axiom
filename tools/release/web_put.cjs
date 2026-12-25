// Use the locked npm publisher, with one permitted request. Do not consult
// project or user npm settings or follow redirects carrying registry access.
const {createRequire} = require('node:module')
const {readFileSync} = require('node:fs')
const {createHash} = require('node:crypto')
const {Agent} = require('node:https')

class SingleWebPut extends Agent {
  addRequest(req, options) {
    if (this.used || options.host !== 'npm.nearhub.cc' || String(options.port) !== '443' ||
        options.rejectUnauthorized === false || req.method !== 'PUT' || req.path !== '/@mostorm%2faxiom')
      throw Error('Unexpected registry request')
    this.used = true
    super.addRequest(req, options)
  }
}

async function upload(cli, archive, integrity, version) {
  const npm = createRequire(cli)
  const {publish} = npm('libnpmpublish')
  const registry = 'https://npm.nearhub.cc/'
  const manifest = JSON.parse(readFileSync('source/package.json','utf8'))
  const data = readFileSync(archive)
  const agent = new SingleWebPut()
  if (manifest.name !== '@mostorm/axiom' || !/^\d+\.\d+\.\d+$/.test(version) || manifest.version !== version || manifest.private !== false ||
      (manifest.tag !== undefined && manifest.tag !== 'latest') ||
      manifest.publishConfig?.tag !== 'latest' || manifest.publishConfig?.access !== 'restricted' ||
      !process.env.NODE_AUTH_TOKEN || 'sha512-' + createHash('sha512').update(data).digest('base64') !== integrity)
    throw Error('Invalid Web publication')
  const result = await publish(manifest, data, {
    registry, '@mostorm:registry':registry, '//npm.nearhub.cc/:_authToken':process.env.NODE_AUTH_TOKEN,
    access:'restricted', defaultTag:'latest', cache:null, agent, strictSSL:true,
    retry:{retries:0}, timeout:210000, npmVersion:npm('../package.json').version
  })
  if (!agent.used || ![200,201].includes(result.status)) throw Error('Unconfirmed publication')
}

if (require.main === module) {
  upload(...process.argv.slice(2)).catch(() => { process.exitCode = 1 })
}
module.exports = {SingleWebPut}
