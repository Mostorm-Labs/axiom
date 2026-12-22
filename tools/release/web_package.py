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
JS_REQUIRED += tuple('internal/cpu-worker-' + name for name in (
    'kernel.mjs', 'kernel.wasm', 'build.mjs', 'client.mjs', 'thread.mjs', 'owner.mjs',
))
