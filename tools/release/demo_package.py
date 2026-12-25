"""Assemble demo consumers separately from the SDK install tree."""
import argparse
import json
from pathlib import Path
import shutil
import sys

sys.path.insert(0, str(Path(__file__).resolve().parents[2]))
from tools.release.web_package import validate_js_features
from tools.release.preview_package import EXTERNAL_FONT_PAYLOAD, copy_file, stage_external_fonts


SHARED = ('demo-controls.mjs', 'demo-controls.d.mts', 'demo-board-file.mjs', 'demo-board-file.d.mts')
WEB_FILES = ('example.html', 'pen-rack.mjs', 'pen-rack.css', 'demo-boards.mjs', 'demo-diagnostics.mjs', 'demo-live.mjs', 'serve.py')
WEB_PROJECT_FILES = ('project-bundle.mjs', 'checkpoint.mjs')
WEB_DEMO_REQUIRED = (*WEB_FILES, 'axiom-live.mjs', 'demo-icon.svg', 'index.html',
                     *('api/' + name for name in SHARED),
                     *('api/' + name for name in WEB_PROJECT_FILES),
                     *EXTERNAL_FONT_PAYLOAD)
WINDOWS_EXAMPLE = ('CMakeLists.txt', 'example.cmake', 'main.cpp',
                   'fixtures/sample.png', 'fixtures/sample.jpg', 'fixtures/sample.webp')


def _stage_shared(repo, output):
    for name in SHARED:
        source = repo / 'demos/shared' / name
        if name.endswith('.d.mts'):
            types = source.read_text(encoding='utf-8').replace("'../../sdk/api/", "'./")
            (output / name).write_text(types, encoding='utf-8')
        else:
            copy_file(source, output / name)


def stage_windows_example(repo, destination):
    for name in WINDOWS_EXAMPLE:
        copy_file(repo / 'demos/windows-cpp' / name, destination / name)


def stage_web_demo(repo, sdk, output):
    """Use only installed SDK assets, even when the caller passes a CMake build directory."""
    if output.is_symlink() or (output.exists() and any(output.iterdir())):
        raise ValueError(f'expected an empty Web Demo directory: {output}')
    output.mkdir(parents=True, exist_ok=True)
    required = validate_js_features(json.loads((sdk / 'package.json').read_text()),
                                    (p.relative_to(sdk).as_posix() for p in sdk.rglob('*') if p.is_file()))
    for name in required:
        if not name.startswith('licenses/'):
            copy_file(sdk / name, output / name)
    shutil.copytree(sdk / 'licenses', output / 'licenses')
    _stage_shared(repo, output / 'api')
    for name in WEB_PROJECT_FILES:
        copy_file(repo / 'sdk/native/node' / name, output / 'api' / name)
    for name in WEB_FILES:
        copy_file(repo / 'demos/web' / name, output / name)
    copy_file(repo / 'packages/axiom-live/index.mjs', output / 'axiom-live.mjs')
    copy_file(repo / 'demos/assets/icon.svg', output / 'demo-icon.svg')
    stage_external_fonts(repo, output)
    copy_file(output / 'example.html', output / 'index.html')


def stage_react_native_sources(repo, output):
    """Keep the historical npm layout and ./demo export for existing Metro consumers."""
    shutil.copytree(repo / 'sdk/api', output / 'api')
    shutil.copytree(repo / 'sdk/react-native/src', output / 'src')
    _stage_shared(repo, output / 'api')
    demo = repo / 'demos/react-native'
    for module in (demo / 'src').iterdir():
        destination = output / 'src' / module.name
        if module.suffix in ('.ts', '.tsx', '.mjs', '.mts'):
            if destination.exists():
                raise ValueError(f'Demo module shadows SDK file: {module.name}')
            copy_file(module, destination)
    for path in (output / 'src').rglob('*'):
        if path.suffix not in ('.ts', '.tsx', '.mts'):
            continue
        source = path.read_text(encoding='utf-8')
        for prefix in ('../../api', '../../../demos/shared', '../../shared', '../../../sdk/api'):
            source = source.replace(f"'{prefix}/", "'../api/")
        source = source.replace("'../../../sdk/react-native/src/", "'./")
        path.write_text(source, encoding='utf-8')
    live = output / 'src/live-windows'
    live.mkdir()
    copy_file(repo / 'packages/axiom-live/index.mjs', live / 'agent.mjs')
    for name in ('host.mjs', 'controls.tsx', 'mounted-local.mjs', 'mounted-local.d.mts', 'slow-draw-ui.tsx',
                 'windows-canvas-mode.ts',
                 'codex-prompt.tsx', 'codex-drawing.mjs', 'codex-drawing.d.mts', 'draw-landing.mjs', 'draw-landing.d.mts'):
        source = (demo / 'live-windows' / name).read_text(encoding='utf-8')
        source = source.replace("'../../../packages/axiom-live/index.mjs'", "'./agent.mjs'")
        source = source.replace("'../../../sdk/api/axiom.mjs'", "'../../api/axiom.mjs'")
        source = source.replace("'../src/", "'../")
        (live / name).write_text(source, encoding='utf-8')
    entry = (demo / 'example.tsx').read_text(encoding='utf-8')
    entry = entry.replace("'../shared/", "'./api/")
    entry = entry.replace("'./live-windows/", "'./src/live-windows/")
    (output / 'example.tsx').write_text(entry, encoding='utf-8')


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--web-sdk', type=Path, required=True, help='Installed js directory')
    parser.add_argument('--output', type=Path, required=True, help='Empty or new Demo directory')
    args = parser.parse_args()
    stage_web_demo(Path(__file__).resolve().parents[2], args.web_sdk.resolve(), args.output)
