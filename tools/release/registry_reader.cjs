// Invoke only from registry_receipt.py, in an empty directory. Let the logged-in
// npm client handle authentication. Never parse npmrc, return config or log errors.
const {createRequire} = require('node:module')
const {Agent} = require('node:https')
const {dirname} = require('node:path')
async function read(cli, path) {
  const npm = createRequire(cli)
  const Config = npm('@npmcli/config')
  const {definitions, flatten, shorthands} = npm('@npmcli/config/lib/definitions')
  const fetch = npm('npm-registry-fetch')
  const registry = 'https://npm.nearhub.cc/'
  if (!/^\/(?:-\/whoami|@mostorm%2faxiom(?:-[a-z-]+)?(?:\/\d+\.\d+\.\d+)?)$/.test(path))
    throw Error()
  const config = new Config({npmPath:dirname(dirname(cli)), definitions, flatten, shorthands,
    argv:[process.execPath,cli,'--registry='+registry,'--@mostorm:registry='+registry]})
  await config.load()
  // npm-registry-fetch follows redirects by default. Permit one exact TLS request only.
  class Once extends Agent {
    addRequest(req, options) {
      if (this.used || options.host !== 'npm.nearhub.cc' || String(options.port) !== '443' ||
          req.method !== 'GET' || req.path !== path || options.rejectUnauthorized === false)
        throw Error()
      this.used = true
      super.addRequest(req, options)
    }
  }
  try {
    const res = await fetch(registry.slice(0,-1) + path, {...config.flat, registry, agent:new Once(),
      cache:null, strictSSL:true, retry:{retries:0}, timeout:15000, headers:{'cache-control':'no-cache'}})
    const {name,version,versions,username,'dist-tags':tags,error} = await res.json()
    if (res.status !== 200 || error !== undefined ||
        (versions !== undefined && (!versions || typeof versions !== 'object' || Array.isArray(versions)))) throw Error()
    return [res.status,{name,version,versions:versions && Object.fromEntries(Object.keys(versions).map(v=>[v,{}])),
      'dist-tags':tags, username:typeof username==='string' && username.trim()?'authenticated':''}]
  } catch (err) {
    const version = path.match(/\/(\d+\.\d+\.\d+)$/)?.[1]
    const missing = err.body?.error
    if (err.statusCode !== 404 || !missing || Object.keys(err.body).length !== 1 ||
        !(['no such package','no such package available'].includes(missing) ||
          (version && missing === "this version doesn't exist: " + version))) throw Error()
    return [404,{error:missing}]
  }
}
read(...process.argv.slice(2)).then(result=>process.stdout.write(JSON.stringify(result)),
  ()=>{process.exitCode=1})
