"""Resolve fixed public handoff configuration after trusted tag admission.

This read-only step has no private key or publication credentials. The caller
must independently verify the admission result and source before calling it.
The corresponding identity is checked only in the isolated receiving job.
"""
from tools.release import candidate_refs
import re

from tools.release import registry_preflight, tag_admission


def retention(requested, policy_limit):
    """Resolve one bounded retention value for every encrypted recovery artifact."""
    if not isinstance(requested, str) or not isinstance(policy_limit, str):
        raise ValueError('Invalid recovery retention')
    desired = requested or '7'
    if (not re.fullmatch(r'[1-9][0-9]{0,2}', desired)
            or not re.fullmatch(r'[1-9][0-9]{0,2}', policy_limit)
            or int(desired) > 365 or int(policy_limit) > 365):
        raise ValueError('Invalid recovery retention')
    return min(int(desired), int(policy_limit))


def resolve(event, admission, recipient):
    try:
        version = admission['version']
        if (event['event'] not in ('push', 'workflow_dispatch') or event['repository'] != tag_admission.REPOSITORY
                or type(event['repository_id']) is not int or event['repository_id'] != tag_admission.REPOSITORY_ID
                or not isinstance(version, str) or not re.fullmatch(tag_admission.SEMVER, version)
                or not candidate_refs.full_ref(event['ref'], version) or event['sha'] != admission['sha']
                or not re.fullmatch(tag_admission.SHA, admission['sha'])
                or type(event['attempt']) is not int or event['attempt'] < 1
                or type(event['run_id']) is not int or event['run_id'] < 1
                or type(event['run_number']) is not int or event['run_number'] < 1
                or not isinstance(event['actor'], str) or not event['actor']
                or type(event['actor_id']) is not int or event['actor_id'] < 1
                or not isinstance(event['triggering_actor'], str) or not event['triggering_actor']
                or not isinstance(recipient, str) or not re.fullmatch(r'age1[a-z0-9]{58}', recipient)):
            raise ValueError('Invalid fixed release configuration')
        packages = registry_preflight.coordinates_at(admission['sha'])
        if (packages.get(registry_preflight.WEB) != version
                or packages.get(registry_preflight.PROTOCOL) != version):
            raise ValueError('Release configuration does not match tagged source')
        return {'recipient': recipient, 'include_mcp': registry_preflight.MCP in packages}
    except (KeyError, TypeError) as error:
        raise ValueError('Missing fixed release configuration') from error
