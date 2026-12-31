"""Authenticate the automatic tag admission output at the release boundary.

This read-only bridge independently checks the current control job and tag;
it never handles signing or publication credentials.
"""
from tools.release import candidate_refs
import json
import os
import re
import sys

from tools.release import registry_preflight, tag_admission, trusted_run, version_release
from tools.release.github_read import GitHubRead


def consume(event, raw, *, api, recipient, role='config'):
    if role not in ('source', 'config', 'identity') or not isinstance(raw, str) or len(raw) > 8192:
        raise ValueError('Invalid admission proof')
    try:
        proof = json.loads(raw)
        candidate = '-rc.' in event['ref']
        fields = {'version', 'sha', 'recipient', 'include_mcp', 'run', 'attempt', 'ref', 'build'}
        fields.update({'candidate'} if candidate else {'tested', 'checks'})
        if (not isinstance(proof, dict) or set(proof) != fields
                or type(proof['run']) is not int or type(proof['attempt']) is not int or type(proof['build']) is not int
                or type(proof['include_mcp']) is not bool
                or not isinstance(proof['recipient'], str) or not re.fullmatch(r'age1[a-z0-9]{58}', proof['recipient'])
                or proof['recipient'] != recipient
                or not isinstance(proof['version'], str) or not re.fullmatch(tag_admission.SEMVER, proof['version'])
                or proof['sha'] != event['sha'] or proof['ref'] != event['ref']
                or not candidate_refs.full_ref(proof['ref'], proof['version'])
                or proof['run'] != event['run_id'] or proof['attempt'] != event['attempt']
                or proof['build'] != event['build']):
            raise ValueError('Admission output does not match this run')
        trusted_run.admit(event, role, api=api)
        if candidate:
            if proof['candidate'] != event['ref'][10:]:
                raise ValueError('Candidate source or run changed')
        else:
            if (type(proof['checks']) is not int or proof['checks'] < 1 or
                    not isinstance(proof['tested'], str) or not re.fullmatch(tag_admission.SHA, proof['tested'])):
                raise ValueError('Invalid original version PR evidence')
            base, pr = version_release.evidence(proof['sha'], proof['tested'], proof['checks'], proof['version'], api=api)
            if not tag_admission.version_scope_verified(base, pr['head']['sha']):
                raise ValueError('Admission does not have the verified version-only source')
        coordinates = registry_preflight.coordinates_at(event['sha'])
        if (coordinates.get(registry_preflight.WEB) != proof['version']
                or coordinates.get(registry_preflight.PROTOCOL) != proof['version']
                or (registry_preflight.MCP in coordinates) != proof['include_mcp']):
            raise ValueError('Admission output differs from tagged source')
        return proof
    except (KeyError, TypeError, json.JSONDecodeError) as error:
        raise ValueError('Malformed admission proof') from error


def main(environ, role):
    event = trusted_run.event_from_environment(environ)
    reader = GitHubRead(environ['GH_TOKEN'])
    proof = consume(event, environ['ADMISSION_PROOF'], api=reader.api,
                    recipient=environ['AXIOM_RELEASE_RECIPIENT'], role=role)
    if environ.get('GITHUB_OUTPUT'):
        with open(environ['GITHUB_OUTPUT'], 'a', encoding='utf-8') as stream:
            print('verified=' + json.dumps(proof, sort_keys=True, separators=(',', ':')), file=stream)
            print('recipient=' + proof['recipient'], file=stream)
            print('include_mcp=' + str(proof['include_mcp']).lower(), file=stream)
            if role == 'config':
                print('target=hosted\napple=03\nvalidation=hosted\nfallback=false', file=stream)
    print('Verified same-run admission output')


if __name__ == '__main__':
    try:
        if len(sys.argv) != 2:
            raise ValueError('Missing admission consumer role')
        main(os.environ, sys.argv[1])
    except Exception:
        sys.exit('Cannot verify admission output')
