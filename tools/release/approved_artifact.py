"""Flat GitHub Actions artifacts for new SDK candidates, one allowlist per role."""
import hashlib
import json
import os
import re
import shutil
import stat

from tools.release.candidate_binding import parse_candidate


def require(condition):
    if not condition:
        raise ValueError('Invalid release artifact')


def filenames(role, version):
    if role == 'npm':
        return {f'mostorm-axiom-{version}.tgz'}
    if role == 'protocol':
        return {'candidate.tgz'}
    if role == 'metadata':
        return {'SHA256SUMS', 'release.json'}
    from tools.release.local_delivery import delivery_roles
    roles = delivery_roles()
    require(role in roles)
    return roles[role]


def binding(context):
    scope, version, _ = parse_candidate(context['tag'].removeprefix('refs/tags/'))
    role = context['role']
    files = context['digests']
    require(context['tag'].startswith('refs/tags/') and context['repository'] == 1306396623 and context['attempt'] == 1
            and re.fullmatch('[0-9a-f]{40}', context['sha'])
            and all(re.fullmatch('[1-9][0-9]*', context[k]) for k in ('run', 'build'))
            and (scope == 'full' or role == 'npm') and set(files) == filenames(role, version)
            and all(re.fullmatch('[0-9a-f]{64}', d) for d in files.values()))
    # Reconstruct the public fields. Never serialize arbitrary job outputs or paths.
    public = {k: context[k] for k in ('repository','tag','sha','run','attempt','build','role','digests')}
    if role != 'npm':
        from tools.release.candidate import contract
        public['contract'] = contract(role)
    require(context == public)
    return json.dumps(public, sort_keys=True, separators=(',', ':')).encode()


def stage(context, directory, root):
    """Give upload-artifact explicit paths, never a directory or glob."""
    data = binding(context)
    target = root/'approved'
    require(not root.is_symlink() and not directory.is_symlink() and target.is_absolute()
            and not any(c in str(target) for c in '\r\n*?[]!'))
    target.mkdir(mode=0o700)
    paths = [target/'binding.json']
    paths[0].write_bytes(data)
    for name, expected in sorted(context['digests'].items()):
        source = directory/name
        info = source.lstat()
        require(stat.S_ISREG(info.st_mode) and info.st_nlink == 1 and not source.is_symlink())
        out = target/name
        with source.open('rb') as src, out.open('xb') as dst:
            shutil.copyfileobj(src, dst)
        with out.open('rb') as stream:
            require(hashlib.file_digest(stream, 'sha256').hexdigest() == expected)
        paths.append(out)
    with open(os.environ['GITHUB_OUTPUT'], 'a', encoding='utf-8') as output:
        print('approved_files<<END_FILES', *paths, 'END_FILES', sep='\n', file=output)


def verify(archive, context, directory=None):
    """Verify against the authenticated receipt before handing the files to a consumer."""
    data = binding(context)
    entries = archive.infolist()
    names = {'binding.json', *context['digests']}
    require(len(entries) == len(names) and {e.filename for e in entries} == names
            and sum(e.file_size for e in entries) <= 2 * 1024**3
            and all(not e.is_dir() and stat.S_IFMT(e.external_attr >> 16) in (0, stat.S_IFREG)
                    and e.orig_filename == e.filename for e in entries))
    require(archive.getinfo('binding.json').file_size == len(data) and archive.read('binding.json') == data)
    for name, expected in context['digests'].items():
        with archive.open(name) as src:
            if directory is None:
                actual = hashlib.file_digest(src, 'sha256').hexdigest()
            else:
                path = directory/name
                with path.open('xb') as dst:
                    shutil.copyfileobj(src, dst)
                with path.open('rb') as stream:
                    actual = hashlib.file_digest(stream, 'sha256').hexdigest()
        require(actual == expected)
