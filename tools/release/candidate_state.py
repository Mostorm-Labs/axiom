"""Pure transitions for a per-version candidate state ref.

The caller must authenticate source, actor, prior run result and tag protection,
then atomically update the state ref and the corresponding annotated tag. This
module performs no Git or network operations and is not an authorization gate.
"""
from dataclasses import dataclass
import json
import re
from tools.release.candidate_binding import Binding, parse_candidate

_SHA = re.compile('[0-9a-f]{40}\\Z')


@dataclass(frozen=True)
class State:
    version: str
    scope: str
    candidate: str
    sha: str
    phase: str
    promotion: str = ''

    def __post_init__(self):
        scope, version, _ = parse_candidate(self.candidate)
        if (version != self.version or scope != self.scope or not isinstance(self.sha, str)
                or not _SHA.fullmatch(self.sha) or self.phase not in ('candidate','promoted')):
            raise ValueError('Invalid candidate state')
        if self.phase == 'candidate' and self.promotion:
            raise ValueError('Unexpected promotion binding')
        if self.phase == 'promoted':
            from tools.release.candidate_binding import parse_annotation
            value = parse_annotation(self.promotion)
            if (value.candidate,value.scope,value.version,value.sha) != (self.candidate,self.scope,self.version,self.sha):
                raise ValueError('Promotion does not match candidate')

    def encode(self):
        return json.dumps(dict(schema=1,version=self.version,scope=self.scope,candidate=self.candidate,
                               sha=self.sha,phase=self.phase,promotion=self.promotion),sort_keys=True,separators=(',',':'))


def next_candidate(previous, name, sha, *, prior_failed=False):
    scope, version, ordinal = parse_candidate(name)
    current = State(version,scope,name,sha,'candidate')
    if previous is None:
        if ordinal != 1:
            raise ValueError('First candidate ordinal must be one')
        return current, True
    if not isinstance(previous, State):
        raise ValueError('Invalid previous candidate state')
    if previous == current:
        return previous, False
    if (previous.phase != 'candidate' or previous.version != version or previous.scope != scope
            or prior_failed is not True or sha == previous.sha or ordinal != parse_candidate(previous.candidate)[2]+1):
        raise ValueError('Candidate transition rejected')
    return current, True


def promote(previous, binding):
    if not isinstance(previous, State) or not isinstance(binding, Binding):
        raise ValueError('Invalid promotion transition')
    wanted = State(binding.version,binding.scope,binding.candidate,binding.sha,'promoted',binding.annotation())
    if previous == wanted:
        return previous, False
    if (previous.phase != 'candidate' or (previous.version,previous.scope,previous.candidate,previous.sha) !=
            (binding.version,binding.scope,binding.candidate,binding.sha)):
        raise ValueError('Promotion transition rejected')
    return wanted, True
