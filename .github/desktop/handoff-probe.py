"""A credential-free, per-run CI-01 handoff directory diagnostic."""
import json
import os
from pathlib import Path
import re
import subprocess
import sys

INSPECT = r'''
$ErrorActionPreference = 'Stop'
try {
  $p = $env:AXIOM_PRIVATE_DIRECTORY
  $parent = [IO.DirectoryInfo]::new([IO.Path]::GetDirectoryName($p))
  if (!$parent.Exists) { 'parent_missing'; exit }
  if ($parent.Attributes -band [IO.FileAttributes]::ReparsePoint) { 'parent_reparse'; exit }
  $user = [Security.Principal.WindowsIdentity]::GetCurrent().User
  $trusted = @($user.Value,'S-1-5-18','S-1-5-32-544')
  $a = [IO.Directory]::GetAccessControl($parent.FullName)
  if (([Security.Principal.NTAccount]$a.Owner).Translate([Security.Principal.SecurityIdentifier]).Value -ne $user.Value) { 'parent_owner'; exit }
  $write = [Security.AccessControl.FileSystemRights]::Write -bor [Security.AccessControl.FileSystemRights]::Delete -bor [Security.AccessControl.FileSystemRights]::DeleteSubdirectoriesAndFiles -bor [Security.AccessControl.FileSystemRights]::ChangePermissions -bor [Security.AccessControl.FileSystemRights]::TakeOwnership
  foreach ($r in $a.GetAccessRules($true,$true,[Security.Principal.SecurityIdentifier])) {
    if ($r.AccessControlType -eq 'Allow' -and ($r.FileSystemRights -band $write) -and $r.IdentityReference.Value -notin $trusted) { 'parent_write'; exit }
  }
  $item = [IO.DirectoryInfo]::new($p)
  if (!$item.Exists) { 'child_missing'; exit }
  if ($item.Attributes -band [IO.FileAttributes]::ReparsePoint) { 'child_reparse'; exit }
  $a = [IO.Directory]::GetAccessControl($p)
  if (([Security.Principal.NTAccount]$a.Owner).Translate([Security.Principal.SecurityIdentifier]).Value -ne $user.Value) { 'child_owner'; exit }
  if (!$a.AreAccessRulesProtected) { 'child_inheritance'; exit }
  foreach ($r in $a.GetAccessRules($true,$true,[Security.Principal.SecurityIdentifier])) {
    if ($r.AccessControlType -eq 'Allow' -and $r.IdentityReference.Value -notin $trusted) { 'child_access'; exit }
  }
  'secure'
} catch { 'inspection_error' }
'''
LABELS = {'parent_missing', 'parent_reparse', 'parent_owner', 'parent_write', 'child_missing',
          'child_reparse', 'child_owner', 'child_inheritance', 'child_access', 'secure', 'inspection_error'}


class Operations:
    def __init__(self, source):
        self.source = source
        self.shell = str(Path(os.environ['SystemRoot']) / 'System32/WindowsPowerShell/v1.0/powershell.exe')

    def call(self, source, path, temp):
        env = {'SystemRoot': os.environ['SystemRoot'], 'TEMP': str(temp), 'TMP': str(temp),
               'AXIOM_PRIVATE_DIRECTORY': str(path)}
        try:
            return subprocess.run([self.shell, '-NoProfile', '-NonInteractive', '-Command', source],
                                  env=env, stdin=subprocess.DEVNULL, capture_output=True, timeout=45)
        except subprocess.TimeoutExpired:
            return 'process_timeout'
        except (OSError, subprocess.SubprocessError):
            return 'process_error'

    def inspect(self, path, temp):
        result = self.call(INSPECT, path, temp)
        if isinstance(result, str) or result.returncode:
            return 'inspection_error'
        label = result.stdout.decode('utf-8', errors='replace').strip()
        return label if label in LABELS else 'inspection_error'

    def create(self, path, temp):
        result = self.call(self.source, path, temp)
        if isinstance(result, str):
            return result
        return 'ok' if result.returncode == 0 else 'process_nonzero'


def probe(root, run, ops):
    if not root.is_absolute() or not re.fullmatch('[1-9][0-9]*', run):
        raise ValueError('invalid diagnostic context')
    sdk, delivery = (root / (prefix + run) for prefix in ('axiom-probe-sdk-', 'axiom-probe-delivery-'))
    results, owned, preexisting = {}, [], set()
    try:
        for name, target in (('sdk', sdk), ('delivery', delivery)):
            if target.exists() or target.is_symlink() or target.is_junction():
                preexisting.add(target)
                results[name] = 'preexisting'
                break
            before = ops.inspect(target, root)
            if before != 'child_missing':
                results[name] = before
                break
            temp = root if name == 'sdk' else sdk / 'tmp'
            called = ops.create(target, temp)
            results[name + '_call'] = called
            state = ops.inspect(target, temp)
            if called == 'ok' and state == 'secure':
                owned.append(target)
            results[name] = 'ok' if called == 'ok' and state == 'secure' else ('child_process' if state == 'secure' else state)
            if results[name] != 'ok':
                break
            if name == 'sdk':
                (sdk / 'tmp').mkdir()
            else:
                again = ops.create(target, temp)
                results['existing_call'] = again
                state = ops.inspect(target, temp)
                results['existing'] = 'ok' if again == 'ok' and state == 'secure' else ('child_process' if state == 'secure' else state)
    except (OSError, ValueError):
        results['probe'] = 'operation_error'
    finally:
        cleanup = True
        try:
            tmp = sdk / 'tmp'
            if sdk in owned and (tmp.exists() or tmp.is_symlink() or tmp.is_junction()):
                if tmp.is_symlink() or tmp.is_junction():
                    cleanup = False
                else:
                    tmp.rmdir()
            for target in reversed(owned):
                if target.is_symlink() or target.is_junction() or ops.inspect(target, root) != 'secure':
                    cleanup = False
                    continue
                target.rmdir()
            cleanup = cleanup and not any(target.exists() or target.is_symlink() or target.is_junction()
                                          for target in (sdk, delivery) if target not in preexisting)
        except OSError:
            cleanup = False
        results['cleanup'] = ('removed' if owned else 'not_created') if cleanup else 'failed'
    return results


def main():
    source = sys.stdin.read(20000)
    if not source or len(source) >= 20000:
        raise ValueError('invalid fixed source')
    result = probe(Path(os.environ['RUNNER_TEMP']), os.environ['GITHUB_RUN_ID'], Operations(source))
    print(json.dumps(result, sort_keys=True, separators=(',', ':')))
    return 0 if result == {'sdk':'ok', 'sdk_call':'ok', 'delivery':'ok', 'delivery_call':'ok',
                           'existing':'ok', 'existing_call':'ok', 'cleanup':'removed'} else 1


if __name__ == '__main__':
    try:
        sys.exit(main())
    except Exception:
        print('{"probe":"context_error","cleanup":"failed"}')
        sys.exit(1)
