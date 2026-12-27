"""Group immutable G1 observations and narrow only unrelated pull requests."""
import os
from pathlib import Path
import re
import subprocess
import sys
import xml.etree.ElementTree as ET

from tools.ci.classify import changed_paths
from tools.ci.checked_ctest import discover, verify, SEMANTIC

OBSERVER = r'^G1CObserverCoverage\.'
BUDGET = (r'^fc08\.section_c\.(SectionHistory\.CompanionRootMembershipBudgetWithValidKeys'
          r'|Accepted/SectionHistoryBudget\.ActualBidirectionalAdmission/[01])$')


def unrelated(paths):
    return bool(paths) and all(
        '..' not in path.split('/') and re.fullmatch(
            r'(?:docs/.+\.md|demos/.+\.(?:css|tsx|jsx|svg)|runtime/render/tests/.+\.cpp)', path)
        for path in paths)


def light(env):
    if env.get('GITHUB_EVENT_NAME') != 'pull_request':
        return False
    try:
        count = int(env['G1_COUNT'])
        return count > 0 and unrelated(changed_paths(env['G1_BASE'], env['G1_HEAD'], count))
    except (KeyError, ValueError, OSError, subprocess.CalledProcessError):
        return False


def run(build, evidence):
    binary = build / 'runtime/semantic/tests/canvas_semantic_g1_04_c_observer_coverage_test'
    report = evidence / 'observer.xml'
    report.unlink(missing_ok=True)
    subprocess.run([binary, '--gtest_output=xml:' + str(report)], check=True)
    cases = ET.parse(report).findall('.//testcase')
    if len({case.get('name') for case in cases}) < 4 or any(
            case.get('status') != 'run' or case.get('result') != 'completed' for case in cases):
        raise RuntimeError('Incomplete G1 observer results')
    exclude = OBSERVER
    joint = os.getenv("RUNNER_OS") == "Linux" and os.getenv("TARGET_KEY") == "linux-x86_64"
    if not joint and light(os.environ):
        print('Unrelated PR: defer the three largest root membership checks', flush=True)
        exclude += '|' + BUDGET
    names = discover(['ctest', '--test-dir', str(build)], SEMANTIC, 856)
    expected = {name for name in names if not re.search(exclude, name)}
    if {name for name in names if re.search(OBSERVER, name)} != {
            'G1CObserverCoverage.' + case.get('name') for case in cases}:
        raise RuntimeError('Observer registration mismatch')
    subprocess.run(['ctest', '--test-dir', build, '--output-on-failure', '--no-tests=error',
                    '-E', exclude, '--output-junit', (evidence / 'ctest.xml').resolve()], check=True)
    verify(expected, evidence / 'ctest.xml')
    if os.getenv('GITHUB_ACTIONS'):
        # The SDK consumer exercises each observer in its own process as well.
        report = evidence / 'consumer-observers.xml'
        report.unlink(missing_ok=True)
        subprocess.run(['ctest', '--test-dir', build, '--output-on-failure', '--no-tests=error',
                        '-R', OBSERVER, '--output-junit', report.resolve()], check=True)
        verify(names - expected, report)


if __name__ == '__main__':
    run(Path(sys.argv[1]), Path(sys.argv[2]))
