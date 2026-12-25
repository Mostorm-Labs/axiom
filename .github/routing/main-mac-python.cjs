// Only the verified main Mac job calls this, before either input step receives a token.
const fs = require('node:fs')
const {spawnSync} = require('node:child_process')

const framework = '/Library/Frameworks/Python.framework/Versions/3.12/bin/'
const candidates = [
  {source: 'python.org', path: framework + 'python3', root: framework},
  {source: 'Homebrew', path: '/opt/homebrew/opt/python@3.12/bin/python3.12',
    root: '/opt/homebrew/Cellar/python@3.12/'}
]
const probe = `
import sys
if sys.implementation.name != "cpython" or sys.version_info[:2] != (3, 12):
    sys.exit(11)
import platform
if sys.platform != "darwin" or platform.machine() != "arm64":
    sys.exit(12)
for code, name in enumerate(("ssl", "venv", "ensurepip", "zlib"), 20):
    try:
        __import__(name)
    except ImportError:
        sys.exit(code)
import ssl, ensurepip
ensurepip.version()
try:
    ssl.create_default_context(cafile="/etc/ssl/cert.pem")
except (OSError, ValueError):
    sys.exit(13)
print(platform.python_version())
`

module.exports = function selectPython(files = fs, run = spawnSync) {
  for (const {source, path, root} of candidates) {
    let executable
    try {
      executable = files.realpathSync(path)
      files.accessSync(executable, fs.constants.X_OK)
    } catch (error) {
      if (error.code === 'ENOENT') continue
      throw Error(source + ' Python 3.12 is inaccessible to the runner account')
    }
    // Resolve the Homebrew opt link once. Never follow it into a checkout or
    // change interpreters if the link moves between the Web and iOS steps.
    if (!executable.startsWith(root) || !/^[a-zA-Z0-9_.@/-]+$/.test(executable) ||
        !/\/bin\/python3(?:\.12)?$/.test(executable))
      throw Error(source + ' Python resolved outside its trusted installation')
    const result = run(executable, ['-I', '-B', '-S', '-c', probe], {
      env: {PATH: '/usr/bin:/bin:/usr/sbin:/sbin'}, encoding: 'utf8', timeout: 15000
    })
    const version = result.stdout?.trim()
    if (result.status !== 0 || !/^3\.12\.\d+$/.test(version)) {
      // Avoid emitting process output, environment variables or local paths.
      const reason = {11: 'expected CPython 3.12', 12: 'expected native macOS arm64',
        13: 'cannot load /etc/ssl/cert.pem', 20: 'cannot import ssl', 21: 'cannot import venv',
        22: 'cannot import ensurepip', 23: 'cannot import zlib'}[result.status]
      throw Error(source + ' Python preflight failed: ' +
        (reason || 'check interpreter startup, ssl, venv, ensurepip and zlib'))
    }
    return {source, executable, version}
  }
  throw Error('Python 3.12 missing for the runner account. Checked ' + candidates.map(c => c.path).join(' and '))
}
