"""Narrow GitHub Release writes for the verified upload-resume executor.

The caller must validate source, same-run manifest, release id and live state
before constructing or calling this transport. It is not connected to the
production workflow. There is no update, delete or overwrite-asset operation.
"""
import http.client
import json
import re
from urllib.parse import quote


class GitHubUpload:
    def __init__(self, release_id, token, *, connection=http.client.HTTPSConnection):
        if (type(release_id) is not int or release_id < 1 or not isinstance(token, str)
                or not re.fullmatch(r'[!-~]+', token)):
            raise ValueError('Invalid GitHub upload configuration')
        self.release_id = release_id
        self.token = token
        self.connection = connection

    def request(self, host, method, path, body, headers, expected_status):
        connection = self.connection(host, timeout=240)
        try:
            connection.request(method, path, body=body, headers={
                'Authorization': 'Bearer ' + self.token, 'User-Agent': 'axiom-release',
                'Accept': 'application/vnd.github+json', 'X-GitHub-Api-Version': '2022-11-28', **headers})
            response = connection.getresponse()
            if response.status != expected_status:
                raise ValueError('GitHub release operation failed')
            value = json.loads(response.read(65537))
            if not isinstance(value, dict):
                raise ValueError('Invalid GitHub release response')
            return value
        except (OSError, http.client.HTTPException, json.JSONDecodeError, UnicodeError):
            raise ValueError('GitHub release operation failed') from None
        finally:
            connection.close()

    def upload(self, name, source):
        if not isinstance(name, str) or not re.fullmatch(r'[A-Za-z0-9][A-Za-z0-9_.-]*', name):
            raise ValueError('Invalid asset name')
        start = source.tell()
        source.seek(0, 2)
        size = source.tell() - start
        source.seek(start)
        if type(size) is not int or size < 1 or size > 2 * 1024**3:
            raise ValueError('Invalid asset length')
        path = '/repos/Mostorm-Labs/axiom/releases/' + str(self.release_id) + '/assets?name=' + quote(name, safe='')
        value = self.request('uploads.github.com', 'POST', path, source,
                             {'Content-Type': 'application/octet-stream', 'Content-Length': str(size)}, 201)
        if (value.get('name') != name or value.get('state') != 'uploaded'
                or type(value.get('id')) is not int or value['id'] < 1):
            raise ValueError('Invalid GitHub upload response')

    def publish(self):
        path = '/repos/Mostorm-Labs/axiom/releases/' + str(self.release_id)
        value = self.request('api.github.com', 'PATCH', path, b'{"draft":false}',
                             {'Content-Type': 'application/json'}, 200)
        if value.get('id') != self.release_id or value.get('draft') is not False:
            raise ValueError('Invalid GitHub publication response')
