#!/usr/bin/env python3
"""Install one RN Demo's pinned dependencies and a matching SDK pair."""
import argparse
from pathlib import Path
import shutil
import subprocess
import sys

ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT))
from tools.release.demo_package import stage_external_fonts
from tools.release.rn_demo import prepare_vendor, restore_macos_framework


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('platform', choices=('android', 'ios', 'macos', 'windows', 'web'))
    source = parser.add_mutually_exclusive_group()
    source.add_argument('--packages', type=Path, help='Directory containing rn-common and rn-<platform>')
    source.add_argument('--native-install', type=Path, action='append',
                        help='Use current checkout and local native install. Repeat for both iOS targets')
    parser.add_argument('--offline', action='store_true', help='Use the npm cache, skip CocoaPods repo updates')
    parser.add_argument('--stage-only', action='store_true', help='Stage SDK input without running npm or CocoaPods')
    args = parser.parse_args()
    platform = args.platform
    host = ROOT / 'demos/react-native/hosts' / platform
    if platform == 'web':
        if args.packages or args.native_install or args.stage_only:
            parser.error('Web uses AXIOM_WEB_SDK_DIR at build or preview time')
    else:
        identity = prepare_vendor(host, platform, args.packages, args.native_install, args.offline)
        print(f'{platform} · Axiom SDK {identity}', flush=True)
        if args.stage_only:
            return
    npm = shutil.which('npm') or 'npm'
    command = [npm, 'ci', '--no-audit', '--no-fund']
    if args.offline:
        command.append('--offline')
    subprocess.run(command, cwd=host, check=True)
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
