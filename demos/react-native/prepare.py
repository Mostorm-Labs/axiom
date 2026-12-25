#!/usr/bin/env python3
"""Install one RN Demo's pinned dependencies and a matching SDK pair."""
import argparse
import hashlib
from pathlib import Path
import shutil
import subprocess
import sys

ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT))
from tools.release.demo_package import stage_external_fonts
from tools.release.rn_demo import check_dependencies, check_installed, prepare_vendor, restore_macos_framework


def windows_install_key(host, npm):
    """The Windows host installs copies of the two local SDK packages."""
    digest = hashlib.sha256()
    digest.update(subprocess.check_output(['node', '--version'], cwd=host))
    digest.update(subprocess.check_output([npm, '--version'], cwd=host))
    files = [host / name for name in ('package.json', 'package-lock.json', '.npmrc')]
    files += sorted(path for path in (host / 'vendor').rglob('*') if path.is_file())
    for path in files:
        digest.update(path.relative_to(host).as_posix().encode('utf-8') + b'\0')
        with path.open('rb') as stream:
            digest.update(hashlib.file_digest(stream, 'sha256').digest())
    return digest.hexdigest()


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('platform', choices=('android', 'ios', 'macos', 'windows', 'web'))
    source = parser.add_mutually_exclusive_group()
    source.add_argument('--packages', type=Path, help='Directory containing rn-common and rn-<platform>')
    source.add_argument('--native-install', type=Path, action='append',
                        help='Use current checkout and local native install. Repeat for both iOS targets')
    parser.add_argument('--offline', action='store_true', help='Use the npm cache, skip CocoaPods repo updates')
    parser.add_argument('--stage-only', action='store_true', help='Stage SDK input without running npm or CocoaPods')
    parser.add_argument('--reuse-npm', action='store_true',
                        help='Reuse this Windows host’s npm install when the lock, SDK and tool versions match')
    args = parser.parse_args()
    platform = args.platform
    if args.reuse_npm and (platform != 'windows' or args.stage_only):
        parser.error('--reuse-npm requires a Windows npm install')
    host = ROOT / 'demos/react-native/hosts' / platform
    if platform == 'web':
        if args.packages or args.native_install or args.stage_only:
            parser.error('Web uses AXIOM_WEB_SDK_DIR at build or preview time')
    else:
        check_dependencies(host, platform)
        identity = prepare_vendor(host, platform, args.packages, args.native_install)
        print(f'{platform} · Axiom SDK {identity}', flush=True)
        if args.stage_only:
            return
    npm = shutil.which('npm') or 'npm'
    if args.reuse_npm:
        modules = host / 'node_modules'
        stamp = modules / '.axiom-rnw-install'
        install_key = windows_install_key(host, npm)
        if (stamp.is_file() and stamp.read_text(encoding='ascii') == install_key and
                (modules / '.package-lock.json').is_file() and (modules / 'react-native/cli.js').is_file() and
                (modules / '@mostorm/axiom-react-native-windows/package.json').is_file() and
                (modules / '@mostorm/axiom-react-native/package.json').is_file()):
            check_installed(host, platform)
            print(f'Reused npm install in {host}', flush=True)
            return
        stamp.unlink(missing_ok=True)
    command = [npm, 'ci', '--no-audit', '--no-fund']
    if args.offline:
        command.append('--offline')
    subprocess.run(command, cwd=host, check=True)
    if platform != 'web':
        check_installed(host, platform)
    if args.reuse_npm:
        stamp.write_text(install_key, encoding='ascii')
    if platform == 'android':
        # RN hashes package-lock.json only. A local adapter can change the
        # native component list without changing its file: dependency.
        (host / 'android/build/generated/autolinking/autolinking.json').unlink(missing_ok=True)
    if platform == 'macos':
        restore_macos_framework(host / 'node_modules/@mostorm/axiom-react-native-macos/native/macos/axiom.framework')
    if platform in ('ios', 'macos'):
        if platform == 'ios':
            stage_external_fonts(ROOT, host / 'ios/AxiomDemoFonts')
            subprocess.run(['swift', 'stage_app_icon.swift', ROOT / 'demos/assets/icon.svg',
                            'ios/AxiomSdkConsumer/Images.xcassets'], cwd=host, check=True)
        subprocess.run(['pod', 'install', '--no-repo-update', f'--project-directory={platform}'],
                       cwd=host, check=True)
    print(f'Prepared {host}')


if __name__ == '__main__':
    main()
