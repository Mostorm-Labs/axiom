"""Strict, side-effect-free candidate and promotion identity primitives.

This module alone does not authorize publication: callers must authenticate
GitHub event and actor, protected refs, complete job results, sealed bytes,
registry state and an exclusive publication lease before using the result.
"""
from dataclasses import dataclass
import json
import re

_COMPONENT = r'(?:0|[1-9][0-9]*)'
_VERSION = rf'{_COMPONENT}\.{_COMPONENT}\.{_COMPONENT}'
_CANDIDATE = re.compile(rf'(?P<prefix>web-)?v(?P<version>{_VERSION})-rc\.(?P<ordinal>[1-9][0-9]*)\Z')
_SHA = re.compile(r'[0-9a-f]{40}\Z')
_DIGEST = re.compile(r'[0-9a-f]{64}\Z')
_MAX_BUILD = 9007199254740991  # lossless JSON/JavaScript integer
_KEYS = frozenset({'schema', 'scope', 'candidate', 'version', 'sha', 'run', 'attempt', 'build', 'manifest_sha256'})


def parse_candidate(name):
    if not isinstance(name, str) or not (match := _CANDIDATE.fullmatch(name)):
        raise ValueError('Invalid candidate tag')
    return ('web' if match['prefix'] else 'full'), match['version'], int(match['ordinal'])


def _positive(value):
    return type(value) is int and value > 0


@dataclass(frozen=True)
class Binding:
    candidate: str
    scope: str
    version: str
    sha: str
    run: int
    attempt: int
    build: int
    manifest_sha256: str

    def __post_init__(self):
        scope, version, _ = parse_candidate(self.candidate)
        if (scope != self.scope or version != self.version or not isinstance(self.sha, str) or not _SHA.fullmatch(self.sha)
                or not all(_positive(x) for x in (self.run, self.attempt, self.build)) or self.build > _MAX_BUILD
                or not isinstance(self.manifest_sha256, str) or not _DIGEST.fullmatch(self.manifest_sha256)):
            raise ValueError('Invalid candidate binding')

    def annotation(self):
        return json.dumps({'schema': 1, 'scope': self.scope, 'candidate': self.candidate, 'version': self.version,
                           'sha': self.sha, 'run': self.run, 'attempt': self.attempt,
                           'build': self.build, 'manifest_sha256': self.manifest_sha256},
                          sort_keys=True, separators=(',', ':'))


def parse_annotation(text):
    def unique(pairs):
        obj = {}
        for key, value in pairs:
            if key in obj:
                raise ValueError('Duplicate annotation field')
            obj[key] = value
        return obj
    if not isinstance(text, str) or len(text) > 4096:
        raise ValueError('Invalid promotion annotation')
    try:
        data = json.loads(text, object_pairs_hook=unique)
        if not isinstance(data, dict) or set(data) != _KEYS or type(data['schema']) is not int or data['schema'] != 1:
            raise ValueError('Invalid promotion annotation fields')
        binding = Binding(**{k: data[k] for k in _KEYS if k != 'schema'})
        if text != binding.annotation():
            raise ValueError('Noncanonical promotion annotation')
        return binding
    except (TypeError, KeyError, json.JSONDecodeError) as error:
        raise ValueError('Invalid promotion annotation') from error


def verify_preflight(binding, *, candidate_ref, source_version, run, artifacts, candidate_names):
    """Check candidate consistency before creating the formal tag.

    The checked snapshot is not a lock. Callers must serialize competing
    candidate/promotion operations and recheck live refs before first writes.
    """
    if not isinstance(binding, Binding) or source_version != binding.version:
        raise ValueError('Candidate version mismatch')
    if candidate_ref != {'name': binding.candidate, 'type': 'tag', 'sha': binding.sha}:
        raise ValueError('Candidate tag target mismatch')
    if (not isinstance(run, dict) or not all(type(run.get(k)) is int for k in ('id', 'attempt', 'number'))
            or run.get('id') != binding.run or run.get('attempt') != binding.attempt
            or run.get('number') != binding.build or run.get('head_sha') != binding.sha
            or run.get('head_branch') != binding.candidate or run.get('status') != 'completed'
            or run.get('conclusion') != 'success'):
        raise ValueError('Candidate run mismatch')
    if (not isinstance(artifacts, dict) or not all(type(artifacts.get(k)) is int for k in ('run', 'attempt', 'build'))
            or artifacts.get('manifest_sha256') != binding.manifest_sha256
            or artifacts.get('run') != binding.run or artifacts.get('attempt') != binding.attempt
            or artifacts.get('build') != binding.build or artifacts.get('sha') != binding.sha):
        raise ValueError('Candidate manifest mismatch')
    if (not isinstance(candidate_names, list) or not all(isinstance(name, str) for name in candidate_names)
            or len(candidate_names) != len(set(candidate_names))):
        raise ValueError('Incomplete candidate snapshot')
    ordinals = []
    for name in candidate_names:
        scope, version, ordinal = parse_candidate(name)
        if version != binding.version or scope != binding.scope:
            raise ValueError('Foreign scope or version candidate')
        ordinals.append(ordinal)
    if binding.candidate not in candidate_names or max(ordinals, default=0) != parse_candidate(binding.candidate)[2]:
        raise ValueError('Candidate superseded')
    return True


def verify_snapshot(binding, *, candidate_ref, formal_ref, source_version, run, artifacts, candidate_names):
    verify_preflight(binding, candidate_ref=candidate_ref, source_version=source_version, run=run,
                     artifacts=artifacts, candidate_names=candidate_names)
    if formal_ref != {'name': ('web-' if binding.scope == 'web' else '') + 'v' + binding.version, 'type': 'tag', 'sha': binding.sha}:
        raise ValueError('Formal tag target mismatch')
    return True
