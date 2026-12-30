"""Plan a same-batch upload recovery without performing any external writes.

The caller must obtain identity and facts from authenticated Actions evidence,
validate all package bytes and signatures, and read the live release and tag.
It must authenticate the release batch binding against a same-run manifest;
plain caller assertions or an unbound draft are not evidence.
This is not wired to the production publisher.
"""
import re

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
        if (not isinstance(release, dict) or release['batch'] != batch or release['tag_name'] != identity['ref'].removeprefix('refs/tags/')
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
        missing = sorted(expected - set(found))
        if missing and not release['draft']:
            raise ValueError('Published release is immutable')
        return missing
    except (KeyError, TypeError, AttributeError) as error:
        raise ValueError('Malformed upload recovery evidence') from error
