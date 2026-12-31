"""Stage the public age archive without credentials. Key-bearing callers only install offline."""
import hashlib
import io
import os
from pathlib import Path
import platform
import re
import stat
import subprocess
import sys
import tarfile
import tempfile
import time
from urllib.parse import urlsplit
import zipfile

VERSION = 'v1.4.0'
BASE = f'https://github.com/FiloSottile/age/releases/download/{VERSION}/age-{VERSION}-'
PINS = {
    ('Linux', 'x86_64'): ('linux-amd64.tar.gz', 19429511, '63d2f666efd5456eff86c956449ecb322f2b6eb6c5a5af4714ebb318650867cd'),
    ('Darwin', 'arm64'): ('darwin-arm64.tar.gz', 18128277, '4df1e454ac5385da12332df159e74c1c834cd59aac80dc084d0dcac3a9ce4876'),
    ('Windows', 'amd64'): ('windows-amd64.zip', 20272849, '127128b0b996b289f83515cf623665c720260cbfbb3546fbf5954e5f50b7b45f'),
}


class Transient(ValueError):
    """Only retry reads that can succeed without a change in policy or inputs."""


def clean_env():
    return {k: os.environ[k] for k in ('SystemRoot', 'TEMP', 'TMP') if k in os.environ}


def get(url, dest, limit, deadline, hop):
    remaining = min(75, deadline - time.monotonic())
    if remaining <= 0:
        raise Transient('download deadline exceeded')
    curl = Path(os.environ['SystemRoot']) / 'System32/curl.exe' if os.name == 'nt' else '/usr/bin/curl'
    # No .curlrc, automatic redirects, auth, URL in argv or raw diagnostics.
    args = [curl, '-q', '--silent', '--globoff', '--proto', '=https', '--connect-timeout', '15',
            '--max-time', str(remaining), '--max-filesize', str(limit), '--output', dest,
            '--write-out', r'%{http_code}\n%{redirect_url}', '--config', '-']
    try:
        result = subprocess.run(args, input=f'url = "{url}"\n'.encode('ascii'), env=clean_env(),
                                capture_output=True, timeout=remaining)
    except subprocess.TimeoutExpired:
        raise Transient(f'{hop} timeout') from None
    except OSError:
        raise ValueError('cannot execute system curl') from None
    code = result.returncode
    if code in (6, 7, 18, 28, 52, 55, 56, 92):
        kind = 'timeout' if code == 28 else 'interrupted' if code in (18, 52, 56, 92) else 'connection'
        raise Transient(f'{hop} {kind} (curl {code})')
    if code:
        kind = {23: 'disk write', 63: 'oversize', 35: 'TLS', 60: 'TLS'}.get(code, 'transport')
        raise ValueError(f'{hop} {kind} failure (curl {code})')
    status, _, location = result.stdout.partition(b'\n')
    if not re.fullmatch(rb'[1-5]\d\d', status.strip()):
        raise ValueError(f'{hop} invalid HTTP status')
    status = int(status)
    if status != (302 if hop == 'release' else 200):
        error = Transient if status in (408, 429, 500, 502, 503, 504) else ValueError
        raise error(f'{hop} HTTP {status}')
    if hop == 'release':
        if re.fullmatch(rb'[!-~]+', location) and not re.search(rb'["#\\]', location):
            try:
                u = urlsplit(location.decode('ascii'))
            except ValueError:
                raise ValueError('invalid release redirect') from None
            if (u.scheme == 'https' and u.netloc == 'release-assets.githubusercontent.com'
                    and u.path.startswith('/') and not u.path.startswith('//')
                    and re.search(r'(?:^|&)(?:sig|X-Amz-Signature)=[^&]+', u.query)):
                return u.geturl()
        raise ValueError('untrusted release redirect')


def reparse(info):
    return getattr(info, 'st_file_attributes', 0) & stat.FILE_ATTRIBUTE_REPARSE_POINT


def checked(path, size, digest):
    info = path.lstat()
    if not stat.S_ISREG(info.st_mode) or info.st_nlink != 1 or reparse(info):
        raise ValueError('unsafe age cache file')
    if info.st_size != size:
        raise ValueError('age archive length mismatch')
    with path.open('rb') as stream:
        data = stream.read(size + 1)
    if len(data) != size or hashlib.sha256(data).hexdigest() != digest:
        raise ValueError('age archive digest mismatch')
    return data


def fetch(path, suffix, size, digest):
    deadline = time.monotonic() + 180
    for attempt in range(3):
        try:
            with tempfile.TemporaryDirectory(dir=path.parent) as scratch:
                dest = Path(scratch) / 'archive'
                url = get(BASE + suffix, Path(scratch) / 'redirect', size, deadline, 'release')
                get(url, dest, size, deadline, 'asset')
                if not dest.exists() or dest.stat().st_size < size:
                    raise Transient('asset interrupted (short response)')
                checked(dest, size, digest)
                if time.monotonic() >= deadline:
                    raise ValueError('download deadline exceeded')
                try:
                    os.link(dest, path)  # Publish only complete bytes, never replace a concurrent entry.
                except FileExistsError:
                    pass
            return
        except Transient as exc:
            if attempt == 2 or time.monotonic() + 2**attempt >= deadline:
                raise
            print(f'age attempt {attempt + 1}: {exc}', flush=True)
            time.sleep(2**attempt)


def cache_root():
    temp = Path(os.environ['RUNNER_TEMP'])
    if not temp.is_absolute() or '..' in temp.parts:
        raise ValueError('invalid runner temp')
    if os.environ['RUNNER_ENVIRONMENT'] == 'github-hosted':
        return temp / 'axiom-age'
    if os.getenv('GITHUB_JOB') == 'native':
        import runpy
        source = runpy.run_path(str(Path(__file__).with_name('apple_source.py')))
        if source['release'](os.environ) or source['manual'](os.environ):
            return temp / ('sdk-' + os.environ['GITHUB_RUN_ID']) / 'age'
    if os.getenv('GITHUB_JOB') == 'build-windows':
        import runpy
        if runpy.run_path(str(Path(__file__).with_name('windows_source.py')))['release'](os.environ):
            return temp / ('sdk-' + os.environ['GITHUB_RUN_ID']) / 'age'
    raise ValueError('unexpected age runner')


# On Windows chmod does not establish an ACL. Fail closed if any principal other
# than the runner, SYSTEM or local administrators can modify a cache ancestor.
WINDOWS_DIRECTORY_CHECK = r"""
$ErrorActionPreference = 'Stop'
$p = $env:AXIOM_AGE_CACHE_DIRECTORY
$item = Get-Item -LiteralPath $p -Force
if (!$item.PSIsContainer -or ($item.Attributes -band [IO.FileAttributes]::ReparsePoint)) { exit 1 }
$acl = Get-Acl -LiteralPath $p
$current = [Security.Principal.WindowsIdentity]::GetCurrent().User.Value
$owner = ([Security.Principal.NTAccount]$acl.Owner).Translate([Security.Principal.SecurityIdentifier]).Value
if ($owner -ne $current) { exit 1 }
$trusted = @($current, 'S-1-5-18', 'S-1-5-32-544')
$write = [Security.AccessControl.FileSystemRights]::Write -bor
         [Security.AccessControl.FileSystemRights]::Delete -bor
         [Security.AccessControl.FileSystemRights]::DeleteSubdirectoriesAndFiles -bor
         [Security.AccessControl.FileSystemRights]::ChangePermissions -bor
         [Security.AccessControl.FileSystemRights]::TakeOwnership
foreach ($rule in $acl.GetAccessRules($true, $true, [Security.Principal.SecurityIdentifier])) {
    if ($rule.AccessControlType -eq 'Allow' -and ($rule.FileSystemRights -band $write) -and
        $rule.IdentityReference.Value -notin $trusted) { exit 1 }
}
"""

WINDOWS_DIRECTORY_CREATE = r"""
$ErrorActionPreference = 'Stop'
$p = $env:AXIOM_AGE_CACHE_DIRECTORY
$parent = Get-Item -LiteralPath ([IO.Path]::GetDirectoryName($p)) -Force
if (!$parent.PSIsContainer -or ($parent.Attributes -band [IO.FileAttributes]::ReparsePoint)) { exit 1 }
if (Test-Path -LiteralPath $p) { exit 0 }
$current = [Security.Principal.WindowsIdentity]::GetCurrent().User
$acl = New-Object Security.AccessControl.DirectorySecurity
$acl.SetOwner($current)
$acl.SetAccessRuleProtection($true, $false)
foreach ($sid in @($current.Value, 'S-1-5-18', 'S-1-5-32-544')) {
    $who = New-Object Security.Principal.SecurityIdentifier($sid)
    $rule = New-Object Security.AccessControl.FileSystemAccessRule($who, 'FullControl', 'ContainerInherit,ObjectInherit', 'None', 'Allow')
    $acl.AddAccessRule($rule)
}
[IO.Directory]::CreateDirectory($p, $acl) | Out-Null
"""


def windows_host():
    return os.name == 'nt'


def check_directory(path):
    info = path.lstat()
    if not stat.S_ISDIR(info.st_mode) or reparse(info):
        raise ValueError('unsafe age cache directory')
    if windows_host():
        env = clean_env() | {'AXIOM_AGE_CACHE_DIRECTORY': str(path)}
        shell = Path(os.environ['SystemRoot']) / 'System32/WindowsPowerShell/v1.0/powershell.exe'
        try:
            result = subprocess.run([shell, '-NoProfile', '-NonInteractive', '-Command',
                                     WINDOWS_DIRECTORY_CHECK], env=env, stdin=subprocess.DEVNULL,
                                    capture_output=True, timeout=15)
        except (OSError, subprocess.SubprocessError):
            raise ValueError('cannot verify age cache directory ACL') from None
        if result.returncode:
            raise ValueError('unsafe age cache directory ACL')
    elif info.st_uid != os.geteuid() or info.st_mode & 0o022:
        raise ValueError('unsafe age cache directory ownership or permissions')


def create_directory(path):
    if not windows_host():
        try:
            path.mkdir(mode=0o700)
        except FileExistsError:
            pass
        return
    env = clean_env() | {'AXIOM_AGE_CACHE_DIRECTORY': str(path)}
    shell = Path(os.environ['SystemRoot']) / 'System32/WindowsPowerShell/v1.0/powershell.exe'
    try:
        result = subprocess.run([shell, '-NoProfile', '-NonInteractive', '-Command',
                                 WINDOWS_DIRECTORY_CREATE], env=env, stdin=subprocess.DEVNULL,
                                capture_output=True, timeout=15)
    except (OSError, subprocess.SubprocessError):
        raise ValueError('cannot create age cache directory') from None
    if result.returncode:
        raise ValueError('cannot create age cache directory')


def check_directory_at(path, stage):
    try:
        check_directory(path)
    except (ValueError, OSError) as error:
        known = ('unsafe age cache directory', 'cannot verify age cache directory ACL',
                 'unsafe age cache directory ACL', 'unsafe age cache directory ownership or permissions')
        reason = str(error) if str(error) in known else 'cannot verify age cache directory'
        raise ValueError(reason + ' (' + stage + ')') from None


def cache_directories(root, prepare):
    temp = Path(os.environ['RUNNER_TEMP'])
    self_hosted = os.environ['RUNNER_ENVIRONMENT'] == 'self-hosted'
    # The runner temp is the boundary. Validate each component before creating
    # the next; never recursively follow an attacker-controlled run directory.
    if self_hosted:
        check_directory_at(temp, 'runner-temp')
        parents = (root.parent, root)
    else:
        parents = (root,)
    for directory in parents:
        if prepare:
            try:
                create_directory(directory)
            except (ValueError, OSError):
                raise ValueError('cannot create age cache directory (' + ('run' if directory == root.parent else 'cache') + ')') from None
        if self_hosted:
            check_directory_at(directory, 'run' if directory == root.parent else 'cache')
        else:
            info = directory.lstat()
            if not stat.S_ISDIR(info.st_mode) or reparse(info):
                raise ValueError('unsafe age cache directory')


def archive(prepare=False):
    suffix, size, digest = PINS[platform.system(), platform.machine().lower()]
    root = cache_root()
    path = root / (digest + '-' + suffix)
    try:
        cache_directories(root, prepare)
        try:
            path.lstat()
        except FileNotFoundError:
            if not prepare:
                raise ValueError('age archive missing offline') from None
            fetch(path, suffix, size, digest)
            print('Downloaded pinned age archive')
        return checked(path, size, digest)
    except OSError:
        raise ValueError('age cache disk I/O failure') from None


def install(folder):
    # Extract from the verified snapshot, never reopen the cache or reuse a mutable executable.
    data = io.BytesIO(archive())
    windows = platform.system() == 'Windows'
    ext = '.exe' if windows else ''
    with zipfile.ZipFile(data) if windows else tarfile.open(fileobj=data, mode='r:gz') as package:
        for name in ('age' + ext, 'age-keygen' + ext):
            target = folder / name
            with target.open('xb') as out, (package.open if windows else package.extractfile)('age/' + name) as src:
                out.write(src.read())
            target.chmod(0o700)
    return folder / ('age' + ext)


def stage(mode):
    if mode not in ('prepare', 'offline') or any(os.getenv(k) for k in (
            'AXIOM_SEALED_IDENTITY', 'GH_TOKEN', 'GITHUB_TOKEN', 'NODE_AUTH_TOKEN', 'AXIOM_STORE_TOKEN')):
        raise ValueError('expected isolated age preparation')
    if mode == 'prepare':
        archive(prepare=True)
    with tempfile.TemporaryDirectory() as tmp:
        binary = install(Path(tmp))
        for tool in (binary, binary.with_name('age-keygen' + binary.suffix)):
            result = subprocess.run([tool, '--version'], env=clean_env(), stdin=subprocess.DEVNULL,
                                    capture_output=True, timeout=10)
            if result.returncode or result.stdout.strip() != VERSION.encode():
                raise ValueError('unexpected age tool version')
    print(f'Verified pinned age {VERSION} and age-keygen offline')


if __name__ == '__main__':
    try:
        stage(sys.argv[1])
    except ValueError as exc:
        sys.exit(f'age staging failed: {exc}')
    except (OSError, subprocess.SubprocessError):
        sys.exit('age staging failed: local extraction or execution')
