"""Plan a same-batch upload recovery without performing any external writes.

The caller must obtain identity and facts from authenticated Actions evidence,
validate all package bytes and signatures, and read the live release and tag.
It must authenticate the release batch binding against a same-run manifest;
plain caller assertions or an unbound draft are not evidence.
This is not wired to the production publisher.
"""
import re

from tools.release import candidate_refs
from tools.release import parallel_policy


def plan(*, identity, facts, digests, expected, release, assets, tag_sha):
    """Return only missing names; reject ambiguous, changed, or foreign batches."""
    try:
        if (not parallel_policy.ready('publish', identity, facts)
                or tag_sha != identity['sha']
                or not isinstance(expected, set) or not expected
                or not isinstance(digests, dict) or set(digests) != expected
                or any(not isinstance(name, str) or not re.fullmatch(r'[A-Za-z0-9][A-Za-z0-9_.-]*', name)
                       or not isinstance(digest, str) or not re.fullmatch('[0-9a-f]{64}', digest)
                       for name, digest in digests.items())):
            raise ValueError('Unverified upload batch')
        batch = {key: identity[key] for key in ('run', 'attempt', 'sha', 'ref', 'build')}
        if (not isinstance(release, dict) or release['batch'] != batch or release['tag_name'] != candidate_refs.release_tag(identity)
                or type(release['draft']) is not bool or not isinstance(assets, list)
                or type(release['asset_count']) is not int or release['asset_count'] != len(assets)):
            raise ValueError('Incomplete release state')
        found = {}
        for asset in assets:
            name = asset['name']
            if (name not in expected or name in found or asset['state'] != 'uploaded'
                    or asset['digest'] != 'sha256:' + digests[name]):
                raise ValueError('Unexpected or changed release asset')
            found[name] = asset['digest']
        from tools.release.batch_manifest import NAME as manifest_name
        if manifest_name in expected and manifest_name not in found and found:
            raise ValueError('Unbound release assets')
        missing = sorted(expected - set(found), key=lambda name: (name != manifest_name, name))
        if missing and not release['draft']:
            raise ValueError('Published release is immutable')
        return missing
    except (KeyError, TypeError, AttributeError) as error:
        raise ValueError('Malformed upload recovery evidence') from error


def execute(*, directory, identity, facts, digests, expected, read_state, upload, publish):
    """Upload missing verified files, then publish a complete draft and read back.

    `read_state` must authenticate the live tag, complete asset listing and
    original same-run batch manifest each time. `upload` must create a named
    asset without replacing an existing one. `publish` may only finalize the
    checked draft. Transport errors stop the operation unless authenticated
    readback proves that the exact attempted operation already succeeded.
    """
    import hashlib
    import os
    from pathlib import Path
    import stat

    root = Path(directory)
    if not root.is_dir() or root.is_symlink():
        raise ValueError('Invalid upload staging directory')

    def snapshot():
        state = read_state()
        missing = plan(identity=identity, facts=facts, digests=digests, expected=expected,
                       release=state['release'], assets=state['assets'], tag_sha=state['tag_sha'])
        return state, missing

    state, missing = snapshot()
    for name in missing:
        state, remaining = snapshot()
        if name not in remaining:
            continue
        flags = os.O_RDONLY | getattr(os, 'O_NOFOLLOW', 0)
        try:
            fd = os.open(root / name, flags)
        except OSError:
            raise ValueError('Cannot read verified upload file') from None
        with os.fdopen(fd, 'rb') as stream:
            info = os.fstat(stream.fileno())
            if not stat.S_ISREG(info.st_mode) or info.st_nlink != 1:
                raise ValueError('Unsafe upload file')
            if hashlib.file_digest(stream, 'sha256').hexdigest() != digests[name]:
                raise ValueError('Upload file differs from verified batch')
            stream.seek(0)
            try:
                upload(name, stream)
            except Exception:
                _, after = snapshot()
                if name in after:
                    raise
            _, after = snapshot()
            if name in after:
                raise ValueError('Uploaded asset missing on readback')
    state, remaining = snapshot()
    if remaining:
        raise ValueError('Incomplete upload')
    if state['release']['draft']:
        try:
            publish()
        except Exception:
            state, remaining = snapshot()
            if remaining or state['release']['draft']:
                raise
        state, remaining = snapshot()
        if remaining or state['release']['draft']:
            raise ValueError('Published release missing on readback')
    return True
