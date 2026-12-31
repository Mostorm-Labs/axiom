"""Narrow authenticated GitHub release reads; never forward the token to storage."""
import http.client
import json
import re
import ssl
from urllib.parse import urlsplit


class GitHubPermissionError(ValueError):
    pass


class GitHubTransportError(ValueError):
    pass


class GitHubResponseError(ValueError):
    pass


class GitHubTransientError(GitHubResponseError):
    """Temporarily unavailable GitHub GET."""


class GitHubRead:
    def __init__(self, token, *, connection=http.client.HTTPSConnection):
        if not isinstance(token, str) or not re.fullmatch(r'[!-~]+', token):
            raise ValueError('Missing GitHub read identity')
        self.token = token
        self.connection = connection

    def request(self, host, path, *, token, accept, limit):
        storage = (r'productionresults[a-z0-9]+\.blob\.core\.windows\.net|'
                   r'results-receiver\.actions\.githubusercontent\.com|'
                   r'release-assets\.githubusercontent\.com|objects\.githubusercontent\.com')
        if (not isinstance(path, str) or not re.fullmatch(r'/[!-~]*', path)
                or (token and (host != 'api.github.com' or token != self.token))
                or (not token and not re.fullmatch(storage, host))
                or type(limit) is not int or not 1 <= limit <= 16*1024**2):
            raise ValueError('Invalid GitHub read operation')
        connection = self.connection(host, timeout=30)
        try:
            headers = {'User-Agent': 'axiom-release', 'Accept': accept}
            if token:
                headers['Authorization'] = 'Bearer ' + token
                headers['X-GitHub-Api-Version'] = '2022-11-28'
            connection.request('GET', path, headers=headers)
            response = connection.getresponse()
            if response.status == 302:
                return 302, response.getheader('Location')
            if response.status in (401, 403):
                raise GitHubPermissionError('GitHub release read denied')
            if response.status in (408, 429, 500, 502, 503, 504):
                raise GitHubTransientError('GitHub read unavailable')
            if response.status != 200:
                raise GitHubResponseError('GitHub release read failed')
            data = response.read(limit + 1)
            if len(data) > limit:
                raise ValueError('GitHub release response too large')
            return 200, data
        except ssl.SSLCertVerificationError:
            raise GitHubResponseError('GitHub TLS verification failed') from None
        except (OSError, http.client.HTTPException):
            raise GitHubTransportError('GitHub release read failed') from None
        finally:
            connection.close()

    def api(self, path):
        if (not isinstance(path, str) or not re.fullmatch(r'[A-Za-z0-9_./?=&%-]+', path)
                or '..' in path and not re.fullmatch(r'compare/[0-9a-f]{40}\.\.\.[0-9a-f]{40}\?per_page=1', path)):
            raise ValueError('Invalid GitHub API path')
        status, value = self.request('api.github.com', '/repos/Mostorm-Labs/axiom/' + path,
                                     token=self.token, accept='application/vnd.github+json', limit=16*1024**2)
        if status != 200:
            raise ValueError('Unexpected GitHub API redirect')
        try:
            return json.loads(value)
        except (UnicodeError, json.JSONDecodeError):
            raise ValueError('Invalid GitHub API response') from None

    def download(self, path, *, artifact):
        # Actions negotiates a redirect using the API media type. Release assets
        # still require binary mode to return bytes instead of JSON metadata.
        accept = 'application/vnd.github+json' if artifact else 'application/octet-stream'
        status, value = self.request('api.github.com', '/repos/Mostorm-Labs/axiom/' + path,
                                     token=self.token, accept=accept, limit=1024**2)
        if status == 200:
            return value
        if not isinstance(value, str):
            raise ValueError('Invalid GitHub asset redirect')
        try:
            url = urlsplit(value)
        except ValueError:
            raise ValueError('Invalid GitHub asset redirect') from None
        allowed = (r'productionresults[a-z0-9]+\.blob\.core\.windows\.net|results-receiver\.actions\.githubusercontent\.com'
                   if artifact else r'release-assets\.githubusercontent\.com|objects\.githubusercontent\.com')
        if (url.scheme != 'https' or not url.hostname or url.netloc != url.hostname
                or not re.fullmatch(allowed, url.hostname) or not url.path.startswith('/')
                or url.path.startswith('//') or url.fragment or not re.search(r'(?:^|&)(?:sig|X-Amz-Signature)=[^&]+', url.query)):
            raise ValueError('Invalid GitHub asset redirect')
        status, data = self.request(url.hostname, url.path + '?' + url.query, token=None,
                                    accept='application/octet-stream', limit=1024**2)
        if status != 200:
            raise ValueError('Unexpected GitHub storage redirect')
        return data

    def artifact(self, artifact_id):
        if type(artifact_id) is not int or artifact_id < 1:
            raise ValueError('Invalid artifact id')
        return self.download('actions/artifacts/' + str(artifact_id) + '/zip', artifact=True)

    def asset(self, asset_id):
        if type(asset_id) is not int or asset_id < 1:
            raise ValueError('Invalid asset id')
        return self.download('releases/assets/' + str(asset_id), artifact=False)
