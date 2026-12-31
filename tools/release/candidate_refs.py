"""Immutable, append-only decisions shared by both scopes of one npm version."""
import re

from tools.release import candidate_binding as binding, candidate_state as state


def public_name(candidate):
    scope, version, _ = binding.parse_candidate(candidate)
    return ('web-' if scope == 'web' else '') + 'v' + version


def release_tag(identity):
    name = identity['ref'].removeprefix('refs/tags/')
    return public_name(name) if '-rc.' in name else name


def version_of(ref):
    if not isinstance(ref, str) or not ref.startswith('refs/tags/v'):
        raise ValueError('Expected a full release ref')
    name = ref[10:]
    if '-rc.' in name:
        return binding.parse_candidate(name)[1]
    if not re.fullmatch('v' + binding._VERSION, name):
        raise ValueError('Invalid version ref')
    return name[1:]


def full_ref(ref, version=None):
    try:
        actual = version_of(ref)
        return version is None or version == actual
    except ValueError:
        return False


def slot(value):
    ordinal = binding.parse_candidate(value.candidate)[2]
    return f'axiom-slot-{value.version}-{ordinal + int(value.phase == "promoted")}'


def annotated(api, name, sha=None):
    item = api('git/ref/tags/' + name)
    obj = item['object']
    if (item['ref'] != 'refs/tags/' + name or obj['type'] != 'tag'
            or not re.fullmatch('[0-9a-f]{40}', obj['sha'])):
        raise ValueError('Expected an annotated tag')
    tag = api('git/tags/' + obj['sha'])
    target = tag['object']
    if (tag['sha'] != obj['sha'] or tag['tag'] != name or target['type'] != 'commit'
            or not re.fullmatch('[0-9a-f]{40}', target['sha']) or (sha and target['sha'] != sha)):
        raise ValueError('Tag target mismatch')
    return target['sha'], tag['message'].removesuffix('\n')


def names(api, prefix):
    # Matching refs returns an array, not the Actions paged object.
    result = api('git/matching-refs/tags/' + prefix)
    if not isinstance(result, list) or len(result) >= 100:
        raise ValueError('Incomplete tag listing')
    refs = [row['ref'] for row in result]
    if len(set(refs)) != len(refs) or any(not ref.startswith('refs/tags/' + prefix) for ref in refs):
        raise ValueError('Invalid tag listing')
    return {ref[10:] for ref in refs}


def inventory(api, version):
    if not re.fullmatch(binding._VERSION, version):
        raise ValueError('Invalid SDK version')
    candidates, formal = set(), set()
    for prefix in ('v' + version, 'web-v' + version):
        for name in names(api, prefix):
            if name == prefix:
                formal.add(name)
            elif name.startswith(prefix + '-rc.'):
                binding.parse_candidate(name)
                candidates.add(name)
    return candidates, formal


def check_slot(api, value):
    if annotated(api, slot(value), value.sha)[1] != value.encode():
        raise ValueError('Missing or inconsistent version decision')


def selected(api, candidate, sha, promotion=None):
    scope, version, number = binding.parse_candidate(candidate)
    prior = state.State(version, scope, candidate, sha, 'candidate')
    if annotated(api, candidate, sha)[1] != prior.encode():
        raise ValueError('Wrong candidate annotation')
    check_slot(api, prior)
    candidates, formal = inventory(api, version)
    if (len(candidates) != number or candidate not in candidates or
            any(binding.parse_candidate(n)[:2] != (scope, version)
                or binding.parse_candidate(n)[2] > number for n in candidates)):
        raise ValueError('Superseded or competing candidate')
    if promotion is None:
        if formal:
            raise ValueError('Version already promoted')
    else:
        final, _ = state.promote(prior, promotion)
        check_slot(api, final)
        if formal != {public_name(candidate)} or annotated(api, public_name(candidate), sha)[1] != promotion.annotation():
            raise ValueError('Promotion does not match the original batch')
    return prior


def promoted(api, tag, sha):
    value = binding.parse_annotation(annotated(api, tag, sha)[1])
    if public_name(value.candidate) != tag or value.sha != sha:
        raise ValueError('Wrong formal release scope')
    selected(api, value.candidate, sha, value)
    return value


def check_origin(identity, api):
    value = promoted(api, release_tag(identity), identity['sha'])
    if (identity['ref'] != 'refs/tags/' + value.candidate or value.version != identity['version']
            or (value.run, value.attempt, value.build) != (identity['run'], identity['attempt'], identity['build'])):
        raise ValueError('Original release batch differs')
    return value



def unoccupied(packages, statuses, releases, version, *, web=False):
    from tools.release import registry_preflight as registry
    expected = {name + '@' + value for name, value in packages.items()}
    if (packages.get(registry.WEB) != version or (not web and packages.get(registry.PROTOCOL) != version)
            or (web and set(packages) != {registry.WEB}) or set(statuses) != expected
            or any(statuses[name + '@' + value] != 'available'
                   and not (name in (registry.PROTOCOL, registry.MCP)
                            and statuses[name + '@' + value] == 'empty initialized')
                   for name, value in packages.items())
            or any(item['tag_name'] in ('v'+version, 'web-v'+version) for item in releases)):
        raise ValueError('Occupied or unverifiable release coordinates')
