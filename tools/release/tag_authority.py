"""Pin the administrator-reviewed, permanent tag rules without giving Actions administration.

GitHub can omit bypass_actors from metadata-only reads. Record the complete
reviewed policy once, and require the same rule IDs, modification times and
visible contents on every write. Missing an approval never implies no bypass.
"""
from datetime import datetime, timezone
import hashlib
import json
import re
import subprocess

from tools.release import promote, version_release
from tools.release.candidate_run import require

ADMIN = dict(actor_type='RepositoryRole', actor_id=5, bypass_mode='always')
PATTERNS = {'refs/tags/v*', 'refs/tags/web-v*', 'refs/tags/axiom-slot-*'}


def snapshot(api, actor_id, creation, immutable, *, review):
    require(all(type(i) is int and i > 0 for i in (actor_id, creation, immutable)) and creation != immutable)
    approved = []
    for number, expected, bypass in ((creation, ['creation'], [ADMIN]), (immutable, ['deletion', 'update'], [])):
        rule = api('rulesets/' + str(number))
        refs = rule['conditions']['ref_name']
        changed = datetime.fromisoformat(rule['updated_at'])
        require(rule['id'] == number and rule['source'] == promote.REPO and rule['source_type'] == 'Repository'
                and rule['target'] == 'tag' and rule['enforcement'] == 'active'
                and set(rule['conditions']) == {'ref_name'} and not refs['exclude']
                and set(refs['include']) == PATTERNS and changed.tzinfo is not None
                and sorted(r['type'] for r in rule['rules']) == expected)
        if review or 'bypass_actors' in rule:
            require(rule['bypass_actors'] == bypass)
        approved.append([number, changed.astimezone(timezone.utc).isoformat(), expected, bypass, sorted(PATTERNS)])
    digest = hashlib.sha256(json.dumps([actor_id, approved], sort_keys=True).encode()).hexdigest()
    return f'{actor_id}/{creation}/{immutable}/{digest}'


def authenticate(api, pin):
    match = re.fullmatch(r'([1-9][0-9]*)/([1-9][0-9]*)/([1-9][0-9]*)/[0-9a-f]{64}', pin)
    require(match)
    actor, creation, immutable = map(int, match.groups())
    require(snapshot(api, actor, creation, immutable, review=False) == pin)
    return actor


def administrator(api, user):
    version_release.maintainer(api, user)
    require(api('collaborators/' + user['login'] + '/permission')['permission'] == 'admin')


if __name__ == '__main__':
    import argparse
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('creation', type=int)
    parser.add_argument('immutable', type=int)
    args = parser.parse_args()
    account = json.loads(subprocess.check_output(['gh', 'api', 'user']))
    administrator(promote.api, account)
    print(snapshot(promote.api, account['id'], args.creation, args.immutable, review=True))
