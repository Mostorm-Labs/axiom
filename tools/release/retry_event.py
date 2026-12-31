"""Validate the explicit full-build retry request before any release authority."""
import re

ALLOWED_INPUTS = {'publish_release', 'reviewed_sha', 'web_preview', 'web_formal', 'protocol_validate',
                  'protocol_publish', 'browser_probe_only', 'web_only', 'protocol_source_run',
                  'protocol_source_revision'}


def validate(event, sha, inputs):
    if event == 'push':
        return
    if event != 'workflow_dispatch' or not isinstance(inputs, dict):
        raise ValueError('Untrusted release event')
    def disabled(value):
        return value is False or isinstance(value, str) and value in ('false', '')
    publish = inputs.get('publish_release')
    if (set(inputs) - ALLOWED_INPUTS or not isinstance(sha, str) or not re.fullmatch('[0-9a-f]{40}', sha)
            or not (publish is True or type(publish) is str and publish == 'true')
            or inputs.get('reviewed_sha') != sha
            or inputs.get('web_preview', 'off') != 'off'
            or ('web_formal' in inputs and not (inputs['web_formal'] is False
                or type(inputs['web_formal']) is str and inputs['web_formal'] == 'false'))
            or any(not disabled(inputs.get(key, 'false')) for key in
                   ('protocol_validate', 'protocol_publish', 'browser_probe_only'))
            or any(inputs.get(key, '') for key in ('web_only', 'protocol_source_run', 'protocol_source_revision'))):
        raise ValueError('Invalid full-build retry inputs')
