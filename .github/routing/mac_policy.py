"""Select a lane once. GitHub schedules any eligible local runner in that lane."""
import os

LABELS = {'02': 'axiom-delivery-490', '03': 'mac-ci-arm64-03'}
MODES = {'auto', 'local-first', 'hosted', *LABELS}


def choose(mode, allowed, seed):
    if mode not in MODES or not allowed or not allowed <= {'hosted', *LABELS}:
        raise ValueError('Invalid Mac policy or empty capability allowlist')
    if mode in {'auto', 'local-first'}:
        local = allowed - {'hosted'}
        if not local or (mode == 'auto' and 'hosted' in allowed and seed % len(allowed) == 0):
            return 'hosted'
        return 'pool' if len(local) == 2 else next(iter(local))
    if mode not in allowed:
        raise ValueError('Requested Mac lacks approval for this operation')
    return mode


def selector(target):
    if target == 'hosted':
        return 'macos-15'
    labels = ['self-hosted', 'macOS', 'ARM64']
    if target != 'pool':
        labels.append(LABELS[target])
    return dict(group='Default', labels=labels)


def plan(env):
    formal = env['PUBLISH'] == 'true'
    if formal and (env['GITHUB_RUN_ATTEMPT'] != '1' or env['PROTECTED'] != 'true'):
        raise ValueError('Publication requires a fresh protected source')
    allowed = set(env['CAPABLE'].split(',')) if formal else {'02', '03', 'hosted'}
    mode = env['MODE'] or ('02' if formal else 'local-first')
    target = choose(mode, allowed, int(env['GITHUB_RUN_ID']))
    if formal:
        sealed = env.get('SEALED') == 'true'
        if sealed or env.get('REVIEWED_FULL') == 'true' or env.get('LINUX_STORAGE') == 'true':
            if sealed or env.get('REVIEWED_FULL') == 'true':
                apple_target(env)
            target = 'hosted'  # Ubuntu owns the protected handoff and publishers.
        elif env.get('FULL_RELEASE') == 'true' and (mode != 'hosted' or allowed != {'hosted'}):
            raise ValueError('Protected handoff requires the hosted coordinator')
        for key in ('NPM', 'HANDOFF' if sealed else 'STORAGE', 'NOTIFY'):
            if env.get(key) != 'true':
                raise ValueError('Missing protected release input ' + key)
        if not sealed and not env.get('STORE_URL', '').startswith('https://'):
            raise ValueError('Private HTTPS storage is required')
    elif env.get('LINUX_STORAGE') == 'true':
        target = 'hosted'
    return target


def apple_target(env):
    # The Linux handoff owner is independent of the native producer.
    if env.get('REVIEWED_FULL') == 'true' and env['PUBLISH'] != 'true':
        return choose(env.get('CHECK_POLICY') or 'local-first', {'02','03','hosted'}, int(env['GITHUB_RUN_ID']))
    if env.get('SEALED') != 'true' and env.get('REVIEWED_FULL') != 'true':
        return 'hosted'
    approved = {('local-first', '02,03'): 'pool', ('02', '02'): '02',
                ('03', '03'): '03', ('hosted', 'hosted'): 'hosted'}
    key = env['MODE'], env['CAPABLE']
    if key not in approved:
        raise ValueError('Invalid Apple producer policy')
    return approved[key]


def validation_target(env):
    formal = env['PUBLISH'] == 'true'
    allowed = set(env['CAPABLE'].split(',')) if formal else {'02', '03', 'hosted'}
    mode = env['MODE'] or ('02' if formal else 'local-first')
    return choose(mode, allowed, int(env['GITHUB_RUN_ID']))


if __name__ == '__main__':
    target = plan(os.environ)
    allowed = os.environ['CAPABLE'].split(',') if os.environ['PUBLISH'] == 'true' else ['02','03','hosted']
    fallback = os.environ['MODE'] in ('', 'auto', 'local-first') and 'hosted' in allowed
    print('apple=' + apple_target(os.environ))
    print('validation=' + validation_target(os.environ))
    print('fallback=' + str(fallback).lower())
    print('target=' + target)
