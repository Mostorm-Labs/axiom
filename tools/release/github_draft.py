"""Narrow GitHub draft creation; never create, update or move a tag directly."""
import http.client
import json
import re

from tools.release import candidate_refs
from tools.release import batch_manifest, parallel_policy


class GitHubDraft:
    def __init__(self, token, *, connection=http.client.HTTPSConnection):
        if not isinstance(token, str) or not re.fullmatch(r'[!-~]+', token):
            raise ValueError('Invalid draft token')
        self.token, self.connection = token, connection

    def create(self, identity, data):
        if not parallel_policy.valid_identity(identity):
            raise ValueError('Invalid draft identity')
        tag = candidate_refs.release_tag(identity)
        payload = dict(tag_name=tag, target_commitish=identity['sha'], draft=True, prerelease=False,
                       name=f"Axiom SDK {identity['version']}.{identity['build']}",
                       body=batch_manifest.release_body(identity, data))
        body = json.dumps(payload, sort_keys=True, separators=(',', ':')).encode()
        connection = self.connection('api.github.com', timeout=240)
        try:
            connection.request('POST', '/repos/Mostorm-Labs/axiom/releases', body=body, headers={
                'Authorization':'Bearer '+self.token, 'User-Agent':'axiom-release',
                'Accept':'application/vnd.github+json', 'X-GitHub-Api-Version':'2022-11-28',
                'Content-Type':'application/json', 'Content-Length':str(len(body))})
            response = connection.getresponse()
            if response.status != 201:
                raise ValueError('Draft creation failed')
            result = json.loads(response.read(65537))
            # GitHub documents target_commitish as unused for an existing tag;
            # the caller independently re-reads the annotated tag after POST.
            if (not isinstance(result, dict) or type(result.get('id')) is not int or result['id'] < 1
                    or any(result.get(key) != value for key, value in payload.items() if key != 'target_commitish')):
                raise ValueError('Unexpected draft response')
            return result['id']
        except (OSError, http.client.HTTPException, json.JSONDecodeError, UnicodeError):
            raise ValueError('Draft creation failed') from None
        finally:
            connection.close()
