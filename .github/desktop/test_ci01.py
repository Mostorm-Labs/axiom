from pathlib import Path
import unittest

from ci01 import qualified
from visual import matches


class Rehearsal(unittest.TestCase):
    def test_fixed_source_and_host(self):
        valid = dict(GITHUB_REPOSITORY_ID='1306396623', GITHUB_REPOSITORY='Mostorm-Labs/axiom',
                     GITHUB_EVENT_NAME='workflow_dispatch', GITHUB_ACTOR='luckievan',
                     GITHUB_TRIGGERING_ACTOR='luckievan', GITHUB_REF='refs/heads/main',
                     GITHUB_WORKFLOW_REF='Mostorm-Labs/axiom/.github/workflows/windows-ci01.yml@refs/heads/main',
                     GITHUB_WORKFLOW_SHA='a'*40, GITHUB_SHA='a'*40, GITHUB_JOB='rehearse',
                     GITHUB_RUN_ATTEMPT='1', GITHUB_RUN_ID='12', PARENT_RUN='12',
                     AXIOM_BUILD_NUMBER='0', DELIVER='false', RUNNER_NAME='windows-ci-01',
                     RUNNER_ENVIRONMENT='self-hosted', RUNNER_OS='Windows', RUNNER_ARCH='X64')
        self.assertTrue(qualified(valid))
        from ci01 import diagnostic
        sample = valid | {'GITHUB_JOB':'diagnostic'}
        self.assertFalse(diagnostic(sample))
        for key in valid:
            with self.subTest(key=key):
                self.assertFalse(qualified(valid | {key:'wrong'}))
        for change in [dict(GITHUB_EVENT_NAME='pull_request'), dict(RUNNER_NAME='windows-ci-02'),
                       dict(GITHUB_RUN_ATTEMPT='2'), dict(AXIOM_RECIPIENT='x'), dict(DELIVER='true')]:
            self.assertFalse(qualified(valid | change))

    def test_visual_change_and_restoration(self):
        white, black = [255]*100, [0]*100
        self.assertTrue(matches(white, black, white))
        self.assertFalse(matches(white, white, white))
        self.assertFalse(matches(white, black, black))
        self.assertFalse(matches(white, black[:1]+white[1:], white))
        self.assertFalse(matches([], [], []))

    def test_compatibility_is_local_and_redacted(self):
        root = Path(__file__).parent
        checks = (root/'readiness.ps1').read_text()
        helper = (root/'compatibility.ps1').read_text()
        self.assertIn("Get-LocalUser -Name 'NearCastRxUi'", helper)
        self.assertIn(r'C:\DevTools\AutoSigning\cer.cer', helper)
        self.assertIn('Test-RxPath $item', helper)
        self.assertIn("Invoke-NearCastRxDesktopTests.ps1", checks)
        self.assertIn('Rehearsal identity changed', checks)
        for forbidden in ('GITHUB_ENV', 'GITHUB_OUTPUT', 'call AutoSign.bat', 'autosign.py', 'Start-Process', 'Export-Pfx', 'SetEnvironmentVariable'):
            self.assertNotIn(forbidden, checks + helper)
        for line in (checks + helper).splitlines():
            if 'Write-' in line or 'Out-File' in line or 'throw ' in line:
                self.assertNotIn('$env:AXIOM_UI_SID', line)
                self.assertNotIn('$env:AXIOM_RUN_SIGNER_DIGEST', line)
        self.assertIn("if ($env:GITHUB_JOB -eq 'preflight') { return }", checks)
        self.assertIn('NOT RUN', checks)
        self.assertNotIn('autosign.ps1', checks.lower())
        rounds = (root/'round.ps1').read_text()
        self.assertEqual(rounds.count('readiness.ps1'), 2)
        self.assertLess(rounds.index('dispatch.ps1'), rounds.rindex('readiness.ps1'))
        self.assertLess(rounds.rindex('readiness.ps1'), rounds.index('finish.py'))

    def test_session_and_inspection_boundaries(self):
        root = Path(__file__).parent
        checks = (root/'readiness.ps1').read_text()
        helper = (root/'compatibility.ps1').read_text()
        identity = (root/'identity.ps1').read_text()
        formal = identity.split('} else {', 1)[0]
        self.assertNotIn('AXIOM_UI_SID', formal)
        self.assertNotIn('Get-SessionStatus', formal)
        self.assertIn('Get-AxiomDesktopRecipient', formal)
        self.assertNotIn('GetOwnerSid', formal)
        self.assertIn('Get-SessionStatus', identity)
        for source in (checks, helper):
            self.assertNotIn('GetOwnerSid', source)
            self.assertIn('Get-SessionStatus', source)
        self.assertIn('$parentsSafe = $exists', checks)
        self.assertIn('$source = $source -and $safe', checks)
        self.assertNotIn('Get-Acl', checks + helper)
        self.assertNotIn('OWNER_UNTRUSTED', checks + helper)
        self.assertLess(checks.index("if ($env:GITHUB_JOB -eq 'preflight') { return }"),
                        checks.index('Get-ToolSnapshot'))
        sign = (root/'autosign.ps1').read_text()
        self.assertLess(sign.index('Copy-SessionTools $toolRoot $stage'), sign.index('call AutoSign.bat'))
        self.assertIn('-enabled ($directorySafe -and $leafSafe)', checks)
        self.assertNotIn('InspectParentOnly', (root/'autosign.ps1').read_text())

    def test_branch_can_only_probe_pinned_scripts(self):
        workflow = (Path(__file__).parents[1]/'workflows/windows-ci01.yml').read_text()
        main, probe = workflow.split('\n  preflight:\n')
        probe, inspect = probe.split('\n  inspect:\n')
        self.assertIn("inputs.mode == 'inspect' && inputs.expected_sha == github.sha", inspect)
        self.assertIn("github.ref == 'refs/heads/luckievan/ci01-handoff'", inspect)
        self.assertIn("ref: 775c03b790220a6d9207abca6f513bfd47bb0589", inspect)
        self.assertIn('persist-credentials: false', inspect)
        self.assertIn('windows-build-signing', inspect)
        self.assertIn('windows-ci-01', inspect)
        self.assertEqual([line.strip() for line in inspect.splitlines() if 'run:' in line],
                         ['run: ./.github/desktop/inspect-handoff.ps1'])
        for forbidden in ('*check', 'round.ps1', 'dispatch.ps1', 'verify.cmd', 'secrets.'):
            self.assertNotIn(forbidden, inspect)
        main, deploy = main.split('\n  deploy:\n')
        deploy, admission = deploy.split('\n  admission:\n')
        for guard in ("inputs.mode == 'admission' && inputs.expected_sha == github.sha",
                      "github.ref == 'refs/heads/main'", "data.object.sha !== context.sha",
                      "windows-ci-01", "persist-credentials: false", "shell: powershell",
                      "PSVersion.ToString(2) -ne '5.1'", "& ./.github/desktop/test-admission.ps1",
                      "ref: ${{ github.sha }}", "- *host", "- *cleanup"):
            self.assertIn(guard, admission)
        for forbidden in ('secrets.', 'deploy.ps1', 'round.ps1', 'sign.ps1', 'verify.cmd',
                          'ADMISSION_TOKEN', 'CI01_ADMITTED', 'upload-artifact', 'continue-on-error'):
            self.assertNotIn(forbidden, admission)
        for guard in ("inputs.mode == 'deploy' && inputs.expected_sha == github.sha",
                      "github.ref == 'refs/heads/main'", "data.object.sha !== context.sha",
                      'windows-ci-01', 'persist-credentials: false', 'deploy.ps1'):
            self.assertIn(guard, deploy)
        for forbidden in ('round.ps1', 'verify.cmd', 'LocalSetup', 'Remove', 'inputs.', 'sign.ps1'):
            self.assertNotIn(forbidden, deploy.split('    steps:')[1])
        for job in (main, probe, inspect, deploy, admission):
            for guard in ("github.actor == 'luckievan'", "github.actor_id == '136231429'",
                          'github.triggering_actor == github.actor', 'github.run_attempt == 1',
                          'github.workflow_sha == github.sha', "github.repository_id == '1306396623'"):
                self.assertIn(guard, job)
        self.assertIn("github.ref == 'refs/heads/main' && inputs.expected_sha == ''", main)
        self.assertIn("github.ref == 'refs/heads/main'", main)
        self.assertIn("data.object.sha !== context.sha", main)
        self.assertIn("inputs.mode == 'preflight' && inputs.expected_sha == github.sha", probe)
        self.assertIn("github.ref == 'refs/heads/luckievan/ci01-session'", probe)
        self.assertIn("ref: 0028912748cadb945b8980d07d3d2eac6ce9039b", probe)
        self.assertIn("persist-credentials: false", probe)
        self.assertIn("if: always() && runner.name == 'windows-ci-01'", main)
        self.assertEqual([line.strip().split('@')[0] for line in probe.splitlines()
                          if line.startswith('      - ')],
                         ['- *host', '- uses: actions/checkout', '- *check', '- *cleanup'])
        for forbidden in ('run:', 'inputs.', 'round.ps1', 'verify.cmd', 'dispatch.ps1'):
            self.assertNotIn(forbidden, probe.split('    steps:')[1])

    def test_no_publication(self):
        workflow = (Path(__file__).parents[1]/'workflows/windows-ci01.yml').read_text()
        for forbidden in ('pull_request', 'secrets.', 'upload-artifact', 'write', 'windows-ci-02'):
            self.assertNotIn(forbidden, workflow)
        self.assertLess(workflow.index('readiness.ps1'), workflow.index('verify.cmd'))
        self.assertLess(workflow.index('verify.cmd'), workflow.index('round.ps1 unsigned'))
        self.assertLess(workflow.index('round.ps1 unsigned'), workflow.index('round.ps1 signed'))

    def test_only_bound_manual_pr(self):
        ref = 'refs/heads/luckievan/ci01-preinstalled'
        valid = dict(GITHUB_REPOSITORY_ID='1306396623', GITHUB_REPOSITORY='Mostorm-Labs/axiom',
                     GITHUB_EVENT_NAME='workflow_dispatch', GITHUB_ACTOR='luckievan',
                     GITHUB_TRIGGERING_ACTOR='luckievan', GITHUB_REF=ref,
                     GITHUB_WORKFLOW_REF='Mostorm-Labs/axiom/.github/workflows/windows-ci01.yml@'+ref,
                     GITHUB_WORKFLOW_SHA='a'*40, GITHUB_SHA='a'*40, GITHUB_JOB='rehearse',
                     GITHUB_RUN_ATTEMPT='1', GITHUB_RUN_ID='12', PARENT_RUN='12',
                     AXIOM_BUILD_NUMBER='0', DELIVER='false', RUNNER_NAME='windows-ci-01',
                     RUNNER_ENVIRONMENT='self-hosted', RUNNER_OS='Windows', RUNNER_ARCH='X64',
                     EXPECTED_SHA='a'*40, CI01_ADMITTED='12/'+'a'*40)
        self.assertTrue(qualified(valid))
        from ci01 import diagnostic
        sample = valid | {'GITHUB_JOB':'diagnostic'}
        self.assertTrue(diagnostic(sample))
        self.assertFalse(qualified(sample))
        self.assertFalse(diagnostic(valid))
        for key in sample:
            self.assertFalse(diagnostic(sample | {key:'wrong'}), key)
        for key in valid:
            self.assertFalse(qualified(valid | {key:'wrong'}), key)
        workflow = (Path(__file__).parents[1]/'workflows/windows-ci01.yml').read_text()
        main, deploy = workflow.split('\n  deploy:\n')
        for job in (main, deploy.split('\n  preflight:')[0]):
            self.assertIn(ref, job)
            self.assertIn('inputs.expected_sha == github.sha', job)
        self.assertIn('*admit', main.split('round.ps1 unsigned\n')[1].split('-SignAfterAdmission')[0])
        self.assertLess(deploy.index('*admit'), deploy.index('deploy.ps1'))
