from importlib.util import module_from_spec, spec_from_file_location
import os
from pathlib import Path
from unittest import TestCase
from unittest.mock import patch

ROOT = Path(__file__).resolve().parents[3]
SHA = 'a' * 40


@patch.dict(os.environ, GITHUB_SHA=SHA, GITHUB_RUN_ID='1234', AXIOM_BUILD_NUMBER='150')
class TestRouting(TestCase):
    def test_manual_run_has_no_publication_or_product_transfer(self):
        workflow = (ROOT/'.github/workflows/sdk-execute.yml').read_text()
        for job in ('identity', 'regression-proof'):
            block = workflow.split('  '+job+':\n', 1)[1].split('    steps:', 1)[0]
            self.assertIn('runs-on: ubuntu-24.04', block)
            self.assertNotIn('self-hosted', block)
        self.assertEqual(workflow.count('actions: write'), 1)
        self.assertIn('permissions: &queue-permissions\n      actions: write\n      contents: read\n    uses: ./.github/workflows/sdk-route.yml', workflow)
        self.assertEqual(workflow.count('actions/upload-artifact'), 6)
        manifest = workflow.split('      - name: Retain immutable verified batch manifest', 1)[1].split('      - name:', 1)[0]
        self.assertIn("github.event_name == 'push'", manifest)
        self.assertIn("startsWith(github.ref, 'refs/tags/v')", manifest)
        self.assertIn('name: axiom-release-batch-${{ github.run_attempt }}.json', manifest)
        self.assertNotIn('secrets.', manifest)
        self.assertEqual(workflow.count('actions/download-artifact'), 0)
        self.assertIn('Verified protocol SHA256', workflow)
        for job in ['publish', 'publish-npm', 'publish-mcp']:
            condition = workflow.split('  '+job+':\n', 1)[1].split('    needs:', 1)[0]
            self.assertIn("startsWith(github.ref, 'refs/tags/v')", condition)
            self.assertIn("github.event_name == 'push' || inputs.publish_release", condition)
        rn = (ROOT/'.github/workflows/rn-execute.yml').read_text()
        self.assertIn("github.event_name != 'pull_request'", rn)
        self.assertIn('github.triggering_actor == github.actor', rn)
        self.assertEqual(rn.count('secrets.'), 0)
        self.assertNotIn('AXIOM_STORE_TOKEN', rn)
        self.assertIn("inputs.release_build_number && ((startsWith(github.ref, 'refs/tags/v')", rn)
        self.assertIn("&& 'axiom-release-producer'", rn)
        self.assertIn("github.event_name == 'push' && 'axiom-transfer-2122' || 'axiom-transfer'", rn)
        self.assertNotIn('contents: write', rn)

    def test_release_has_no_pr_trigger_and_boundary_is_hosted_only(self):
        release = (ROOT/'.github/workflows/sdk-execute.yml').read_text()
        self.assertNotIn('  pull_request:', release)
        self.assertNotIn('pull_request_target:', release)
        self.assertIn("direct=${{ github.event_name != 'pull_request' }}", release)
        self.assertIn('persist-credentials: false', release)
        boundary = (ROOT/'.github/workflows/ci-boundary-contract.yml').read_text()
        self.assertEqual(boundary.count('runs-on: ubuntu-24.04'), 2)
        self.assertNotIn('self-hosted', boundary)
        self.assertNotIn('pull_request_target:', boundary)
        self.assertEqual(boundary.count('persist-credentials: false'), 3)

    def test_emsdk_paths_on_both_pr_hosts(self):
        from tools.release.build_preview import emsdk_node
        root = Path('emsdk')
        for host, binary, npm in [('nt','node.exe','node_modules/npm/bin/npm-cli.js'),
                                  ('posix','bin/node','lib/node_modules/npm/bin/npm-cli.js')]:
            with patch.object(os, 'name', host):
                node, cli = emsdk_node(root)
            self.assertEqual(node,root/'node/24.19.0_64bit'/binary)
            self.assertEqual(cli,root/'node/24.19.0_64bit'/npm)

    def test_pr_packages_require_matching_merge_sha_and_build(self):
        import json
        import tempfile
        import zipfile
        module = spec_from_file_location('pr_summary', ROOT / '.github/routing/pr_summary.py')
        summary = module_from_spec(module)
        module.loader.exec_module(summary)
        version = json.loads((ROOT / 'sdk/version.json').read_text())['version']
        with tempfile.TemporaryDirectory() as temp, patch.dict(
                os.environ, ROOT=temp, RUNNER_ENVIRONMENT='github-hosted', AXIOM_BUILD_NUMBER='150',
                GITHUB_STEP_SUMMARY=temp+'/summary'):
            folder = Path(temp) / 'packages'
            folder.mkdir(parents=True)
            for name in ['axiom-sdk-windows.zip', 'axiom-demo-windows.zip']:
                with zipfile.ZipFile(folder/name, 'w') as archive:
                    archive.writestr('manifest.json', json.dumps(dict(
                        source_revision=SHA, version=version, buildNumber=150)))
            summary.record('windows')
            self.assertEqual((Path(temp)/'summary').read_text().count('SHA256'), 2)
            for change in [dict(AXIOM_BUILD_NUMBER='151'), dict(GITHUB_SHA='b'*40)]:
                with patch.dict(os.environ, **change), self.assertRaises(ValueError):
                    summary.record('windows')

    def test_public_prs_never_select_persistent_workers(self):
        import subprocess
        code = """
const assert = require('node:assert/strict')
const expression = process.argv[1]
const run = new Function('github','vars','inputs','startsWith','needs','cancelled','return !!('+expression+')')
const base = {repository:'Mostorm-Labs/axiom',actor:'luckievan',triggering_actor:'luckievan',sha:'abc',
              event:{inputs:{},repository:{private:false},pull_request:{user:{login:'luckievan'},
                     head:{repo:{full_name:'Mostorm-Labs/axiom'}}}},base_ref:'main',
              ref:'refs/heads/ci/reviewed',event_name:'pull_request'}
function check(changes, inputs, expected) {
  assert.equal(run({...base,...changes},{},inputs,(s,p)=>s.startsWith(p),{credentials:{result:'success',outputs:{admission:'proof'}}},()=>false),expected)
}
  check({}, {}, true) // hosted identity only
  const manual={event_name:'workflow_dispatch',ref:'refs/heads/feature'}
  check(manual, {}, false)
  check(manual, {reviewed_sha:'abc'}, true)
  check(manual, {reviewed_sha:'def'}, false)
  check({...manual,triggering_actor:'external'}, {reviewed_sha:'abc'}, false)
  check({...manual,ref:'refs/heads/main'}, {}, true)
  check({...manual,ref:'refs/heads/main',actor:'external',triggering_actor:'external'}, {}, false)
  check({event_name:'push',ref:'refs/tags/v2.3.0'}, {}, true)
"""
        text = (ROOT/'.github/workflows/sdk-execute.yml').read_text()
        guard = text.split('  identity:',1)[1].split('    if: >-',1)[1].split('    runs-on:',1)[0]
        subprocess.run(['node','-e',code,' '.join(guard.split())],check=True)

    def test_chunked_public_fonts_must_match_git_objects(self):
        import subprocess
        import tempfile
        script = """
const assert = require('node:assert/strict')
const restore = require(process.argv[1])
const [cwd, sha] = process.argv.slice(2)
const blob = Buffer.alloc(1024 * 1024 + 5, 65)
let attempts = 0
global.fetch = async (url, options) => {
  assert(url.startsWith('https://raw.githubusercontent.com/Mostorm-Labs/axiom/' + sha + '/'))
  assert.deepEqual(Object.keys(options.headers), ['Range'])
  const [start, limit] = options.headers.Range.slice(6).split('-').map(Number)
  const end = Math.min(limit, blob.length - 1)
  if (++attempts === 1) throw Error('network')
  return new Response(blob.subarray(start, end+1), {status:206, headers:{
    'Content-Range':'bytes ' + start + '-' + end + '/' + blob.length}})
}
async function test() {
  // Explicit null disables the real runner cache for transport and integrity probes.
  const uncached = (revision, api) => restore(cwd, revision, api, null)
  await assert.rejects(uncached('0'.repeat(40)), /Unexpected revision/)
  await uncached(sha)
  assert.equal(attempts, 5)
  const fs = require('node:fs')
  const host = {RUNNER_NAME:'mac-ci-arm64-03-Gin',RUNNER_ENVIRONMENT:'self-hosted',RUNNER_OS:'macOS',
    RUNNER_ARCH:'ARM64',GITHUB_EVENT_NAME:'push',GITHUB_REPOSITORY:'Mostorm-Labs/axiom',
    GITHUB_JOB:'native',AXIOM_RELEASE_MAC_ID:'666'}
  const dir = restore.macFontCache(host,'darwin')
  assert.ok(dir.endsWith('/Library/Caches/axiom-ci-public-v1/fonts'))
  assert.equal(restore.macFontCache({...host,RUNNER_NAME:'mac-ci-arm64-02'},'darwin'),dir)
  assert.equal(restore.macFontCache({...host,GITHUB_JOB:'verify',GITHUB_EVENT_NAME:'workflow_dispatch',
    AXIOM_MAIN_MAC_ID:'666'},'darwin'),dir)
  for (const patch of [{RUNNER_NAME:'mac-ci-arm64-03'}, {AXIOM_RELEASE_MAC_ID:'490'},
    {RUNNER_ENVIRONMENT:'github-hosted'}, {GITHUB_EVENT_NAME:'pull_request'}, {GITHUB_JOB:'verify'},
    {GITHUB_REPOSITORY:'fork/axiom'}, {RUNNER_ARCH:'X64'}])
    assert.equal(restore.macFontCache({...host,...patch},'darwin'),undefined)
  const cache = cwd + '/.git/font-cache'
  await restore(cwd, sha, undefined, cache)
  assert.equal(attempts, 7) // both synthetic fonts have the same Git identity
  await restore(cwd, sha, undefined, cache)
  assert.equal(attempts, 7)
  const seed = cache + '/' + fs.readdirSync(cache)[0]
  fs.writeFileSync(seed, 'damaged')
  await restore(cwd, sha, undefined, cache)
  assert.equal(attempts, 9)
  const second = fs.mkdtempSync(require('node:os').tmpdir()+'/font-reader-')
  try {
    fs.cpSync(cwd,second,{recursive:true})
    fs.unlinkSync(seed)
    await Promise.all([cwd,second].map(root=>restore(root,sha,undefined,cache)))
    assert.equal(attempts,13)
    assert.deepEqual(fs.readFileSync(seed),blob)
    assert.equal(fs.readdirSync(cache).length,1)
  } finally { fs.rmSync(second,{recursive:true,force:true}) }
  fs.writeFileSync(seed,'old')
  const rename = fs.renameSync
  fs.renameSync = (tmp,path)=>{
    assert.equal(path,seed)
    assert.deepEqual(fs.readFileSync(tmp),blob)
    assert.equal(fs.readFileSync(seed,'utf8'),'old')
    throw Error('interrupted')
  }
  try { await assert.rejects(restore(cwd,sha,undefined,cache), /interrupted/) }
  finally { fs.renameSync = rename }
  assert.equal(fs.readdirSync(cache).length,1)
  const api = {request: async (endpoint, args) => {
    assert.equal(endpoint, 'GET /repos/{owner}/{repo}/git/blobs/{file_sha}')
    assert.equal(args.request.redirect, 'error')
    assert.equal(args.owner + '/' + args.repo, 'Mostorm-Labs/axiom')
    assert.match(args.file_sha, /^[a-f0-9]{40}$/)
    return {data: blob}
  }}
  await uncached(sha, api)
  blob[0] = 0
  await assert.rejects(restore(cwd,sha,undefined,cache), /Unexpected font/)
  assert.equal(fs.readFileSync(seed,'utf8'),'old')
  await assert.rejects(uncached(sha, api), /Unexpected font/)
  await assert.rejects(uncached(sha), /Unexpected font/)
}
test().catch(err => {console.error(err); process.exitCode = 1})
"""
        with tempfile.TemporaryDirectory() as tmp:
            def git(*args):
                return subprocess.check_output(['git', *args], cwd=tmp, text=True).strip()
            git('init', '--quiet')
            for file in ['imported/Xiaolai/Xiaolai-Regular.ttf', 'noto-sans-cjk-sc/NotoSansCJKsc-Regular.otf']:
                path = Path(tmp)/'assets/fonts'/file
                path.parent.mkdir(parents=True)
                path.write_bytes(b'A' * (1024 * 1024 + 5))
            git('add', 'assets')
            git('-c', 'user.name=test', '-c', 'user.email=test@example.invalid', '-c', 'commit.gpgsign=false',
                'commit', '-m', 'test', '--quiet')
            git('sparse-checkout', 'set', '--no-cone', '/.github/')
            subprocess.run(['node','-e',script,ROOT/'.github/routing/restore-fonts.cjs',tmp,git('rev-parse','HEAD')],
                           check=True)
            self.assertFalse(git('status', '--porcelain'))
