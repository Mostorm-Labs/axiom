// Three per-run leaf certificates, no CA, private key, or package bytes in job outputs.
import https from 'node:https'
import net from 'node:net'
import {X509Certificate, createHash} from 'node:crypto'
import {createReadStream, createWriteStream, readFileSync, statSync, lstatSync, renameSync, rmSync} from 'node:fs'
import {join} from 'node:path'
import {pipeline} from 'node:stream/promises'
import {setTimeout as sleep} from 'node:timers/promises'

const {GITHUB_RUN_ID: run, GITHUB_SHA: sha, RUNNER_TEMP: temp, ROLE: role} = process.env
const root = join(temp, '..', 'axiom-delivery-' + run)
if (!/^[1-9][0-9]*$/.test(run) || lstatSync(root, {throwIfNoEntry: false})?.isDirectory() !== true) throw Error('No delivery directory')
const credentials = {
  key: readFileSync(join(root, 'tls/key.pem')),
  cert: readFileSync(join(root, 'tls/cert.pem')),
  minVersion: 'TLSv1.3',
}
function receipt(name) {
  const data = JSON.parse(process.env[name.toUpperCase() + '_RECEIPT'])
  if (data.role !== name || data.run !== run || data.revision !== sha) throw Error('Foreign receipt')
  data.cert = Buffer.from(data.cert, 'base64')
  data.pin = new X509Certificate(data.cert).fingerprint256
  return data
}
const mac = receipt('web')
const privateIP = /^(?:192\.168\.|10\.|172\.(?:1[6-9]|2\d|3[01])\.)/
if (!Number.isInteger(mac.port) || mac.port < 49152 || mac.port > 65535 ||
    !mac.hosts.length || !mac.hosts.every(ip => net.isIPv4(ip) && privateIP.test(ip))) throw Error('Expected private endpoints')
const limit = 512 * 1024 * 1024
const names = {
  windows: /^axiom-(?:sdk|demo)-windows\.zip$/,
  winrn: /^mostorm-axiom-react-native-windows-\d+\.\d+\.\d+\.tgz$/,
}
function files(client) {
  const entries = Object.entries(client.digests)
  if (entries.length !== (client.role === 'windows' ? 2 : 1) ||
      !entries.every(([name, hash]) => names[client.role].test(name) && /^[a-f0-9]{64}$/.test(hash))) throw Error('Unexpected Windows package')
  return entries
}

async function receive() {
  const clients = [receipt('windows'), receipt('winrn')]
  const pending = new Map(clients.flatMap(client => files(client).map(([name, digest]) =>
    ['/' + name, {name, digest, pin: client.pin}])))
  async function put(req, res) {
    const item = pending.get(req.url)
    const length = Number(req.headers['content-length'])
    if (req.method !== 'PUT' || !item || item.busy || req.socket.getPeerCertificate().fingerprint256 !== item.pin ||
        !Number.isSafeInteger(length) || length < 1 || length > limit) {
      res.writeHead(403).end()
      return
    }
    const dest = join(root, item.name)
    const tmp = dest + '.part'
    item.busy = true
    try {
      const hash = createHash('sha256')
      req.on('data', chunk => hash.update(chunk))
      await pipeline(req, createWriteStream(tmp, {flags:'wx', mode:0o600}))
      if (statSync(tmp).size !== length || hash.digest('hex') !== item.digest) throw Error('Wrong package digest')
      renameSync(tmp, dest)
      pending.delete(req.url)
      console.log('::notice::Received and verified ' + item.name)
      res.writeHead(201).end()
    } catch {
      rmSync(tmp, {force:true})
      item.busy = false
      res.writeHead(400).end()
    }
  }
  const servers = []
  try {
    for (const host of mac.hosts) {
      const server = https.createServer({...credentials, ca:clients.map(c => c.cert), requestCert:true,
        rejectUnauthorized:true, handshakeTimeout:5000, requestTimeout:120000}, (req, res) => {
        put(req, res).catch(() => res.destroy())
      })
      await new Promise((ok, fail) => server.once('error', fail).listen(mac.port, host, ok))
      servers.push(server)
    }
    console.log('Waiting for three mutually authenticated uploads on private interfaces')
    const deadline = Date.now() + 600000
    while (pending.size && Date.now() < deadline) await sleep(500)
    if (pending.size) throw Error('Timed out waiting for ' + [...pending.keys()].join(', '))
  } finally {
    for (const server of servers) {
      server.close()
      server.closeAllConnections()
    }
    console.log('Closed Axiom HTTPS listeners')
  }
}

async function send() {
  const client = receipt(role)
  const deadline = Date.now() + 570000
  for (const [name] of files(client)) {
    const path = join(root, name)
    const length = statSync(path).size
    if (length > limit) throw Error('Package too large')
    let sent = false
    while (!sent && Date.now() < deadline) {
      for (const host of mac.hosts) {
        try {
          await new Promise((ok, fail) => {
            const req = https.request({...credentials, ca:mac.cert, rejectUnauthorized:true, agent:false,
              host, servername:'axiom-web-' + run + '.invalid', port:mac.port, path:'/' + name, method:'PUT',
              headers:{'Content-Length':length}}, res => {
              res.resume()
              if (res.statusCode === 201) ok()
              else fail(Error('Rejected handoff'))
            })
            req.on('error', fail)
            const timer = setTimeout(() => req.destroy(Error('Connection deadline')), 5000)
            req.on('close', () => clearTimeout(timer))
            req.once('socket', socket => socket.once('secureConnect', () => {
              clearTimeout(timer)
              if (!socket.authorized || socket.getPeerCertificate().fingerprint256 !== mac.pin) {
                req.destroy(Error('Wrong server'))
                return
              }
              req.setTimeout(120000, () => req.destroy(Error('Transfer deadline')))
              createReadStream(path).on('error', e => req.destroy(e)).pipe(req)
            }))
          })
          sent = true
          console.log('::notice::Delivered ' + name)
          break
        } catch (err) {
          if (!['ECONNREFUSED','ETIMEDOUT','EHOSTUNREACH','ENETUNREACH','ECONNRESET'].includes(err.code) &&
              err.message !== 'Connection deadline') throw err
        }
      }
      if (!sent) await sleep(3000)
    }
    if (!sent) throw Error('Mac receiver did not become available')
  }
}
try {
  if (role === 'web') await receive()
  else await send()
} finally {
  rmSync(join(root,'tls'), {recursive:true,force:true})
}
