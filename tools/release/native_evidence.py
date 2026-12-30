"""Bind native evidence artifact IDs to the exact run and attempt."""
import re


def verify(outputs, *, run, attempt, sha, api):
    if (not re.fullmatch('[1-9][0-9]*', run) or not re.fullmatch('[1-9][0-9]*', attempt)
            or not re.fullmatch('[0-9a-f]{40}', sha)):
        raise ValueError('Invalid native evidence identity')
    names = {'ios_device':'ci-native-evidence-ios-arm64-',
             'ios_simulator':'ci-native-evidence-ios-simulator-arm64-',
             'android_arm':'ci-native-evidence-android-arm64-v8a-',
             'android_x64':'ci-native-evidence-android-x86_64-',
             'adapter':'gt-g0-13-apple-xctest-' + sha + '-'}
    ids = set()
    for role, prefix in names.items():
        value = outputs[role]
        if not isinstance(value, str) or not re.fullmatch('[1-9][0-9]*', value) or value in ids:
            raise ValueError('Missing or duplicate native evidence')
        ids.add(value)
        item = api('actions/artifacts/' + value)
        source = item['workflow_run']
        if (item['id'] != int(value) or item['name'] != prefix + attempt or item['expired'] is not False
                or not re.fullmatch('sha256:[0-9a-f]{64}', item['digest'])
                or type(item['size_in_bytes']) is not int or item['size_in_bytes'] < 1
                or source['id'] != int(run) or source['head_sha'] != sha
                or source['repository_id'] != 1306396623 or source['head_repository_id'] != 1306396623):
            raise ValueError('Native evidence belongs to another batch')
    return True
