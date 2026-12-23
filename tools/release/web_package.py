"""Required files shared by Web SDK consumers, Demo staging and release verification."""

JS_REQUIRED = (
    'axiom.mjs', 'axiom.d.mts', 'internal/axiom.mjs', 'internal/anchor-layer.mjs',
    'api/axiom.mjs', 'api/axiom.d.mts', 'api/scene-json.md', 'api/scene-json.schema.json', 'api/internal/controller.mjs',
    'api/internal/transport.mjs', 'api/internal/transport.d.mts',
    'api/internal/scene-json.mjs',
    'api/internal/managed-fonts.mjs', 'api/internal/managed-fonts.d.mts',
    'api/internal/values.mjs', 'api/internal/values.d.mts', 'axiom.wasm',
    'pointer_input.mjs', 'text_input.mjs', 'package.json', 'README.md',
    'licenses/nlohmann-json-LICENSE.MIT',
    'licenses/fonts/Excalifont-OFL.txt', 'licenses/fonts/NotoSansLatin-OFL.txt',
)
JS_BASE_REQUIRED = JS_REQUIRED + tuple('internal/cpu-worker-' + name for name in (
    'kernel.mjs', 'kernel.wasm', 'build.mjs', 'client.mjs', 'thread.mjs', 'owner.mjs',
))
JS_IMPORT_REQUIRED = ('internal/nearhub-worker.mjs', 'internal/nearhub-planner.mjs',
                      'internal/nearhub-planner.wasm')
JS_COMMANDS_REQUIRED = ('api/internal/web-commands.mjs', 'api/internal/web-command-schema.mjs')
JS_REQUIRED = JS_BASE_REQUIRED + JS_IMPORT_REQUIRED + JS_COMMANDS_REQUIRED


def required_js(package):
    features = package.get('axiomFeatures', {})
    if not isinstance(features, dict):
        raise ValueError('invalid Web feature metadata')
    enabled = features.get('nearhubLegacyImport', True)
    if not isinstance(enabled, bool):
        raise ValueError('invalid NearHub feature metadata')
    commands = features.get('webCommands', False)
    if not isinstance(commands, bool):
        raise ValueError('invalid Web command feature metadata')
    return JS_BASE_REQUIRED + (JS_IMPORT_REQUIRED if enabled else ()) + (JS_COMMANDS_REQUIRED if commands else ())


def validate_js_features(package, names):
    required = required_js(package)
    names = set(names)
    missing = set(required) - names
    if missing:
        raise ValueError('missing required Web SDK assets: ' + ', '.join(sorted(missing)))
    if not package.get('axiomFeatures', {}).get('nearhubLegacyImport', True) and set(JS_IMPORT_REQUIRED) & names:
        raise ValueError('disabled NearHub importer contains worker assets')
    return required
