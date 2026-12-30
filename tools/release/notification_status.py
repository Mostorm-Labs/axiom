"""Narrow append-only GitHub status transport for a release notification claim."""
import http.client
import json
import re

from tools.release import github_read, recovery_state


class NotificationStatus:
    def __init__(self, token, sha, run, *, connection=http.client.HTTPSConnection):
        if (not isinstance(token, str) or not re.fullmatch(r'[!-~]+', token)
                or not isinstance(sha, str) or not re.fullmatch('[0-9a-f]{40}', sha)
                or type(run) is not int or run < 1):
            raise ValueError('Invalid notification status identity')
        self.token, self.sha, self.run, self.connection = token, sha, run, connection
        self.reader = github_read.GitHubRead(token, connection=connection)
        self.url = f'https://github.com/Mostorm-Labs/axiom/actions/runs/{run}'

    @staticmethod
    def validate_context(context):
        if not isinstance(context, str) or not re.fullmatch('axiom-release-notification/[0-9a-f]{64}', context):
            raise ValueError('Invalid notification status context')

    def claims(self, context):
        self.validate_context(context)
        statuses = recovery_state.items(self.reader.api, 'commits/' + self.sha + '/statuses')
        selected = sorted((status for status in statuses if status.get('context') == context), key=lambda item:item['id'])
        for status in selected:
            if (status.get('creator', {}).get('id') != 41898282
                    or status.get('creator', {}).get('login') != 'github-actions[bot]'
                    or status.get('target_url') != self.url or status.get('state') not in ('pending', 'success', 'failure')):
                raise ValueError('Untrusted notification status')
        return [status['state'] for status in selected]

    def write(self, context, state):
        self.validate_context(context)
        if state not in ('pending', 'success', 'failure'):
            raise ValueError('Invalid notification status state')
        payload = {'state':state, 'context':context, 'target_url':self.url,
                   'description':'Axiom release notification ' + {'pending':'claimed','success':'accepted',
                                                                    'failure':'reconciled not delivered'}[state]}
        body = json.dumps(payload, sort_keys=True, separators=(',', ':')).encode()
        client = self.connection('api.github.com', timeout=30)
        try:
            client.request('POST', '/repos/Mostorm-Labs/axiom/statuses/' + self.sha, body=body, headers={
                'Authorization':'Bearer '+self.token, 'User-Agent':'axiom-release',
                'Accept':'application/vnd.github+json', 'X-GitHub-Api-Version':'2022-11-28',
                'Content-Type':'application/json', 'Content-Length':str(len(body))})
            response = client.getresponse()
            if response.status != 201:
                raise ValueError('Notification status write failed')
            result = json.loads(response.read(65537))
            if (not isinstance(result, dict) or type(result.get('id')) is not int or result['id'] < 1
                    or any(result.get(key) != value for key, value in payload.items())):
                raise ValueError('Unexpected notification status response')
        except (OSError, http.client.HTTPException, UnicodeError, json.JSONDecodeError):
            raise ValueError('Notification status write failed') from None
        finally:
            client.close()
