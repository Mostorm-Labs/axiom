# W19 unified Session verification

The non-installed `axiom_w19_session` executable uses the real private Session,
a raster surface and the normal OperationEngine, resource and Scene owners.
The test needs BUILD_TESTING, CANVAS_BUILD_SEMANTIC, CANVAS_BUILD_RENDER,
CANVAS_SEMANTIC_ENABLE_PROTOBUF and CANVAS_RENDER_ENABLE_SKIA_HEADLESS enabled.
Use the locked Semantic and Skia packages and an Emscripten build configured
with emcmake. Keep the emulator set to Node.

```sh
cmake --build "$NATIVE" --target axiom_w19_session --parallel 1
ctest --test-dir "$NATIVE" -j1 --no-tests=error --output-on-failure -R '^W19UnifiedThemeSession$'
cmake --build "$WEB" --target axiom_w19_session --parallel 1
ctest --test-dir "$WEB" -j1 --no-tests=error --output-on-failure -R '^W19UnifiedThemeSession$'
"$NATIVE/sdk/common/axiom_w19_session" >native.json
node "$WEB/sdk/common/axiom_w19_session.js" >wasm.json
"$NATIVE/sdk/common/axiom_w19_session" --reopen <wasm.json
node "$WEB/sdk/common/axiom_w19_session.js" --reopen <native.json
```

Each producer allocates independent identities. Compare each fixture's bytes
with its own recapture in the other executable. The supplied restore metadata
is test data for the accepted generation. A checkpoint alone proves neither
storage durability nor network acknowledgement.

## Scope

1. A permitted, attached Session commits an unmodified first component with
   a Shape/1 solid fill. Runtime verifies the four identities in the returned
   receipt against this owner's accepted operation and live mapping.
2. One further intent creates a second root, a fixed-width vertical Frame
   with a Shape and a RichText/2 child. The paragraph has one run with a
   full-length anchored range. The same color variable targets both the
   ordinary shape and the mapped occurrence. Separate spacing and text style
   variables share its two modes. The four canonical objects have 19 document
   identities and one scoped paragraph identity.
3. A single operation changes only the active mode. A single audited read
   checks all four effects against the published Scene and actual shaped
   glyphs. Raster export samples both fills and checks text ink extent.
   A new Session reopens version 4, recaptures identical bytes and selects
   the original mode through a new operation.
4. Unsupported detach, undo and redo each reject while the checkpoint,
   generation, history size, publication queue and projection stay unchanged.
   Other component or text graph shapes require separate admission work.

## Fonts and recovery

The combined graph uses the installed implicit managed face
`noto-sans-latin` from `assets/fonts/managed.json` (resource
`bd33d3f01e91dea357eb3d95bbcfd0f5`). Its 102860 bytes have SHA-256
`bb503d94910220312c70ffcec3612e5ccf082405b72c7da273d5ca904838f905`.
The SDK Session embeds the startup fonts through AxiomManagedFonts.cmake.
The ordinary Session open command takes the checkpoint bytes, document ID,
revision, recovery frontier, checkpoint digest and resource binding. The
private recovery path checks the installed faces against their catalog
before measuring the text in the disposable candidate. Missing faces,
mismatched bytes or unsupported resource entries prevent publication.
No host font path, test-provided font buffer, or process-global registry of
loaded bytes is required. The standalone RuntimeComposition entry lacks the
Session font supplier and must reject this graph. No SDK creation command
is added. The older standalone layout profile still uses its explicit
prebound font manifest.

Node covers the WASM Session and software renderer. Browser and WebGL2
qualification are separate.

## Installed Release restore boundary

Run each original W19 Session JSON in a fresh Node process against the
ordinary Release install with testing and qualification disabled.

```sh
for source in native web; do
  node verification/w19-theme/installed-open.mjs "$SDK_JS" "$INPUTS/w19-$source.json" || exit 1
done
```

The probe supplies an empty mount and deliberately unavailable WebGL2.
Wrong identity and digest must fail before either canvas requests a context.
The authentic checkpoint must reach both context requests and report
`WEBGL_UNAVAILABLE`. This catches a trap during restore in the actual
installed engine, whose stack is linked separately from the Session tests.
Only the offline browser probe can establish successful public open, live
presentation, PNG pixels and recapture through this facade.
