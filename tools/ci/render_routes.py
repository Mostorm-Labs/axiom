"""Reviewed render drivers and private compilation edges, never commands from the diff."""
from pathlib import PurePosixPath
import re

ROOT = 'runtime/render/'
MANIFEST = ROOT + 'CMakeLists.txt'

# task -> (CTest, build target, driver). All run in the locked Mac SDK graph.
DRIVERS = {
    'render-cpu': (
        ('G5CpuExactKernel', 'axiom_cpu_exact_kernel_tests', 'cpu_exact_kernel'),
        ('G5CpuWorkerProtocol', 'axiom_cpu_worker_protocol_tests', 'cpu_worker_protocol')),
    'render-geometry': (
        ('G5CanonicalPreparedBody', 'axiom_canonical_prepared_body_tests', 'canonical_prepared_body'),
        ('G5EraseExactHit', 'axiom_erase_hit_tests', 'erase_hit'),
        ('G5RenderDamage', 'axiom_render_damage_tests', 'damage_ownership')),
    'render-frame': (
        ('G5RenderExecution', 'axiom_render_execution_tests', 'render_execution'),
        ('G3FrameState', 'axiom_render_frame_state_tests', 'frame_state_contract'),
        ('G3FrameOrchestration', 'axiom_render_frame_orchestration_tests', 'frame_orchestration'),
        ('G3Visibility', 'axiom_render_visibility_tests', 'visibility_resolver')),
    'render-cache': (('G5RenderCache', 'axiom_render_cache_tests', 'render_cache'),),
    'render-text': (('G47TextPipeline', 'axiom_text_pipeline_tests', 'text_pipeline'),),
    'render-headless': (
        ('G3HeadlessCanvasDemo', 'axiom_render_headless_canvas_demo_tests', 'headless_canvas_demo'),
        ('G3HeadlessSkia', 'axiom_render_headless_skia_tests', 'skia_headless_backend')),
    'render-gpu': (
        ('G5GpuResourceRecovery', 'axiom_gpu_resource_recovery_tests', 'gpu_resource_recovery'),
        ('G5GpuRetirementContract', 'axiom_gpu_retirement_contract_tests', 'gpu_retirement_contract')),
    'render-brush': (
        ('G4SkiaBrushPrimitiveDab', 'axiom_render_skia_brush_primitive_tests', 'skia_brush_primitive'),
        ('G4SkiaChalkTexture', 'axiom_render_chalk_texture_tests', 'chalk_texture'),
        ('G4SkiaChalkContinuousTexture', 'axiom_render_chalk_continuous_texture_tests', 'chalk_continuous_texture')),
}
# A later graph may register these tests. Never infer them from a file name,
# assume a pending branch is installed, or silently discard a removed test.
EXTENSIONS = {
    'render-background': ('G5BackgroundBatching', 'axiom_render_cache_tests', 'render_cache'),
    'render-bounds': ('G5LayerBounds', 'axiom_render_cache_tests', 'render_cache'),
    'render-batch': ('G5SkiaBatch', 'axiom_render_batch_tests', 'skia_batch'),
    'render-objects': ('G5SkiaObjectRuns', 'axiom_render_object_run_tests', 'skia_object_run'),
}
TESTS = {task: {test: target for test, target, _ in rows} for task, rows in DRIVERS.items()}
TESTS.update({task: {test: target} for task, (test, target, _) in EXTENSIONS.items()})
DRIVER_TASKS = {f'tests/{src}_test.cpp': task for task, rows in DRIVERS.items() for _, _, src in rows}
DRIVER_TASKS.update({f'tests/{src}_test.cpp': task for task, (_, _, src) in EXTENSIONS.items()
                     if src != 'render_cache'})
# Map private headers to an actual consuming TU. Missing edges restore the baseline.
INCLUDES = {
    'compact_contour_skia_path.hpp': 'skia_prepared_geometry.cpp',
    'erase_feedback_damage.hpp': 'skia_render_cache.cpp',
    'navigation_mask_plan.inc': 'selection_region_geometry.cpp',
    'skia_dab_batch.hpp': 'skia_brush_renderer.cpp',
    'skia_erase_mask.hpp': 'skia_headless_backend.cpp',
    'skia_lru.hpp': 'skia_headless_backend.cpp',
    'skia_mask_history.hpp': 'skia_mask_history.cpp',
    'skia_render_cache_internal.hpp': 'skia_render_cache.cpp',
    'transient_display_state.hpp': 'skia_renderer.cpp',
}
SOURCES = {
    'cpu': 'cpu_exact_path_kernel.cpp cpu_worker_protocol.cpp',
    'geometry': 'damage_tracker.cpp selection_region_geometry.cpp compact_contour_skia_path.hpp '
                'erase_feedback_damage.hpp navigation_mask_plan.inc skia_prepared_geometry.cpp '
                'prepared_body_job.cpp brush_outline_skia_path.cpp',
    'frame': 'frame_plan.cpp render_execution.cpp render_group_manager.cpp visibility_resolver.cpp '
             'presentation_tracker.cpp runtime_frame_coordinator.cpp',
    'cache': 'skia_render_cache.cpp skia_render_cache_internal.hpp skia_navigation_tiles.cpp '
             'navigation_pixel_validity.cpp skia_mask_history.cpp skia_mask_history.hpp '
             'skia_ink_layers.cpp skia_erase_mask.hpp transient_display_state.hpp skia_lru.hpp',
    'text': 'skia_text_resources.cpp',
    'skia': 'skia_headless_backend.cpp skia_scene_renderer.cpp skia_object_runs.cpp skia_renderer.cpp '
            'skia_ink_backend.cpp skia_surface_provider.cpp',
    'brush': 'skia_compact_material.cpp skia_brush_renderer.cpp skia_dab_batch.hpp material_preview_cache.cpp',
}
PRIVATE = {'src/' + name: group for group, names in SOURCES.items() for name in names.split()}
EXTRA = {
    'cpu': 'cpu geometry',
    'geometry': 'cpu geometry cache',
    'frame': 'frame geometry cache',
    'cache': 'cache geometry gpu',
    'text': 'text headless',
    'skia': 'headless gpu cache text brush geometry',
    'brush': 'brush cache geometry',
}


def manifest(git, ref):
    entry = git('ls-tree', ref, '--', MANIFEST)
    if not entry.startswith(b'100644 blob '):
        return ''
    return git('show', ref + ':' + MANIFEST).decode('utf-8', 'replace')


def declarations(content):
    # Only literal CTest declarations. Conflicting names/targets fail in the
    # executor which requires a built driver and exactly one executed test.
    return set(re.findall(r'(?m)^\s*add_test\(\s*NAME\s+(\w+)\s+COMMAND\s+(\w+)\b', content))


def registered(content):
    pairs = declarations(content)
    return {task for task, (name, target, _) in EXTENSIONS.items() if (name, target) in pairs}


def bound(content, source):
    """Require a literal source on the reviewed target. Comments/other drivers do not count."""
    if source in DRIVER_TASKS:
        task = DRIVER_TASKS[source]
        rows = DRIVERS[task] if task in DRIVERS else [EXTENSIONS[task]]
        name, target, _ = next(row for row in rows if source == f'tests/{row[2]}_test.cpp')
        if (name, target) not in declarations(content):
            return False
        pattern = rf'add_executable\(\s*{target}\s+'
    else:
        pattern = r'(?:add_library\(\s*canvas_runtime_render\s+STATIC|target_sources\(\s*canvas_runtime_render\s+PRIVATE)\s+'
    return any(source in arguments.split() for arguments in re.findall(
        rf'(?m)^\s*{pattern}([^()#]*)\)', content))


def boundary(git, path, relative, refs, manifests):
    base, ancestor, head, merge = refs
    consumer = INCLUDES.get(PurePosixPath(path).name)
    binding = 'src/' + consumer if consumer else relative
    if not all(manifests) or len(set(manifests)) != 1 or not bound(manifests[0], binding):
        return 'render build graph or registration changed'
    for ref in set(refs):
        if not git('ls-tree', ref, '--', path).startswith(b'100644 blob '):
            return 'added, removed, renamed or nonregular render input'
        if consumer:
            source = ROOT + binding
            if (not git('ls-tree', ref, '--', source).startswith(b'100644 blob ') or
                    f'#include "{PurePosixPath(path).name}"'.encode() not in git('show', ref + ':' + source).splitlines()):
                return 'private include edge not found'
    for old, new in {(ancestor, head), (base, merge)}:
        diff = git('diff', '--no-ext-diff', '--no-textconv', '-U0', old, new, '--', path)
        lines = [line[1:].strip() for line in diff.split(b'\n@@', 1)[-1].splitlines()
                 if line.startswith((b'+', b'-'))]
        if not lines or b'Binary files' in diff:
            return 'no verifiable text modification'
        for line in lines:
            if re.search(rb'__APPLE__|TARGET_OS_|__IPHONE|__ENVIRONMENT_|__builtin_available|@available|EMSCRIPTEN|_WIN32|__ANDROID__|extern\s+"C"|__declspec|\bimport\b', line):
                return 'platform or export contract changed'
            if relative in DRIVER_TASKS and re.fullmatch(rb'#include "\.\./src/\w+\.hpp"', line):
                continue
            if line.startswith(b'#') and not re.fullmatch(
                    rb'#include\s+(?:<[a-z0-9_]+>|"(?:canvas/render/|include/(?:core|effects)/)?[\w]+\.h(?:pp)?")', line):
                return 'conditional or unrecognized include changed'
    return ''


def route(git, path, original, refs, mode, enabled):
    relative = path.removeprefix(ROOT)
    driver, group = DRIVER_TASKS.get(relative), PRIVATE.get(relative)
    if not (driver or group or relative in ('CMakeLists.txt', 'tools/embed_binary.py')
            or relative.startswith('include/')):
        return None
    manifests = [manifest(git, ref) for ref in dict.fromkeys(refs)]
    if driver or group:
        kind = 'test' if driver else group
        tasks = {driver} if driver else {'render-' + value for value in EXTRA[group].split()}
        why = boundary(git, path, relative, refs, manifests)
        if relative == 'src/selection_region_geometry.cpp':
            why = 'selection semantics require full consumer coverage'
        if driver in EXTENSIONS and driver not in registered(manifests[-1]):
            # A new file alone cannot create a CMake target. A dropped base
            # registration is re-added below, so CTest will reject its absence.
            tasks = {'render-brush', 'render-cache'}
            why = 'unregistered test source: retain baseline and existing drivers'
        if not why and (not enabled or mode == 'legacy'):
            why = 'protected edit or legacy dispatch'
    else:
        kind = ('interface' if relative.startswith('include/') else
                'resources' if relative.startswith('tools/') else 'build')
        why = 'shared render ' + kind + ': retain all baseline consumers'
        tasks = set(DRIVERS) if kind != 'resources' else {'render-brush', 'render-cache', 'render-headless'}
    if tasks & {'render-cache', 'render-brush', 'render-headless', 'render-geometry', 'render-text'}:
        for content in manifests:
            tasks.update(registered(content))
    if not driver:
        # Only audited, non-graphics, in-place translation units. Platform
        # selectors, private headers and changed build graphs retain all SDKs.
        sliced = not why and mode == 'enabled' and kind in ('cpu', 'frame')
        tasks.update(('webgl', 'jni', 'apple-runtime' if sliced else 'apple-build', 'native-link'))
        if kind in ('resources', 'build', 'interface', 'brush', 'skia'):
            tasks.add('materials')
        if kind == 'interface':
            tasks.add('native-abi')
    if kind == 'resources':
        tasks.add('embed-assets')
    if why and 'rnw' in original:
        tasks.add('rnw-link')
    lanes = set(original) if why else set()
    if not driver:
        lanes.add('headless')
    anchor = INCLUDES.get(PurePosixPath(path).name)
    return lanes, tasks, dict(owner='render-' + kind, edges=[path + ' -> ' +
                              (ROOT + 'src/' + anchor if anchor else MANIFEST)],
                              evidence=[MANIFEST, *sorted(tasks)], tasks=sorted(tasks), rollout=mode,
                              decision=why or ('registered test driver only' if driver else
                                               'private render input; verify native and Web graphics consumers'))
