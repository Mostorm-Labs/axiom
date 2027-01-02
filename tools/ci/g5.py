"""Required G5 drivers by capability. Keep the inventory independent of CMake discovery."""
import json
from pathlib import Path
import subprocess
import sys


def cases(driver, names):
    return {name: driver for name in names.split()}


# No native Linux archive in r1-full-skia-sdk.lock.json.
CPU = {
    "G5GpuRetirementContract": "axiom_gpu_retirement_contract_tests",
    "G5TileWork": "axiom_tile_work_tests",
    "G5RenderDamage": "axiom_render_damage_tests",
    "G5ObjectInteractionLayoutIdentity": "axiom_object_interaction_continuity_r2_tests",
    "G5GeometryChunkLocality": "canvas_g5_geometry_chunk_locality",
    **cases("axiom_shared_scene_tests",
            "G5SharedScenePayload G5SharedSceneSnapshot G5SharedSceneIndex G5SharedSceneReaders"),
    **cases("axiom_ur2c_mask_scene_tests",
            "G5UR2CMaskOnlyScene G5UR2CMixedMaskScene G5UR2CAtomicRecovery G5MixedIndependentInkInsert"),
}

HEADLESS = {
    **CPU,
    "G5TemporaryRetirementSafetyRaster": "axiom_temporary_retirement_safety_tests",
    "G5ConvergenceContextRelease": "axiom_g5_convergence_context_tests",
    "G5SkiaBatch": "axiom_render_batch_tests",
    "G5SkiaObjectRuns": "axiom_render_object_run_tests",
    "G5SkiaChunkRangeEntry": "axiom_render_skia_chunk_range_entry_tests",
    "G5HotPreviewTile": "axiom_hot_preview_tile_tests",
    "G5CornerJoin": "axiom_corner_join_tests",
    "G5FountainCrest": "axiom_corner_join_tests",
    "G5PreparedGeometry": "axiom_prepared_geometry_tests",
    "G5NavigationOverview": "axiom_navigation_overview_tests",
    "G5TransientReference": "axiom_transient_reference_tests",
    "G5RenderMemoryBudget": "axiom_render_memory_budget_tests",
    "G5Ur0ObservationIdentity": "axiom_g5_observation_identity_tests",
    "G5CpuLocalExactNumeric": "axiom_cpu_local_exact_numeric_tests",
    "G5CpuLocalExactCornerContact": "axiom_cpu_local_exact_numeric_tests",
    "G5CpuLocalExactIdentity": "axiom_cpu_local_exact_protocol_tests",
    "G5CpuLocalExactCompatibility": "axiom_cpu_local_exact_compatibility_tests",
    "G5CpuContourReuse": "axiom_cpu_contour_reuse_tests",
    "G5CpuCandidateExecutor": "axiom_cpu_candidate_executor_tests",
    "G5CpuExactKernel": "axiom_cpu_exact_kernel_tests",
    "G5CpuWorkerProtocol": "axiom_cpu_worker_protocol_tests",
    "G5CpuPostworkerReplayReuse": "axiom_cpu_postworker_replay_tests",
    "G5CpuHistoryCache": "axiom_cpu_history_cache_tests",
    "G5CpuHistoryCustody": "axiom_cpu_history_custody_tests",
    "G5CpuPendingProtocol": "axiom_cpu_pending_protocol_tests",
    "G5CpuPendingLongPath": "axiom_cpu_pending_long_path_tests",
    "G5CpuPrefixContinuation": "axiom_cpu_prefix_continuation_tests",
    "G5CanonicalPreparedBodyBounded": "axiom_canonical_prepared_body_tests",
    "G5PreparedBodyIndex": "axiom_prepared_body_index_tests",
    "G5RenderExecution": "axiom_render_execution_tests",
    "G5EraseExactHit": "axiom_erase_hit_tests",
    "G5EraseExactCanonical": "axiom_erase_exact_canonical_tests",
    "G5LongQueryPreparationPath": "axiom_long_query_preparation_tests",
    "G5ExactHistoryPathMemory": "axiom_exact_history_path_memory_tests",
    "G5ExactHistoryPathResidency": "axiom_exact_history_path_residency_tests",
    "G5ExactOwnerResidency": "axiom_exact_owner_residency_tests",
    "G5ExactQueryWorkingSet": "axiom_exact_query_working_set_tests",
    "G5UR2ACompositionProof": "axiom_ur2a_current_composition_tests",
    "G5UR2DSelectionLocality": "axiom_ur2d_selection_up_tests",
    "G5NavigationMaskRepair_control_reaper": "axiom_nmr_cache_pressure_probe",
    "G5NavigationMaskRepair_control_adoption": "axiom_nmr_source_adoption_probe",
    **cases("axiom_settled_zoom_start_tests", "G5HighDensityInsertedInkRaster G5SettledZoomStart G5ColdZoomConnector"),
    **cases("axiom_shared_scene_tests", "G5SharedSceneRetention G5SharedSceneParity G5NavigationBackgroundPrewarm"),
    **cases("axiom_ur2b_exact_query_tests",
            "G5UR2BExactParity G5UR2BExactLocality G5UR2BExactInvalidation G5UR2BExactPressure"),
    **cases("axiom_ur2c_mask_history_tests",
            "G5UR2CHistoryInvalidation G5UR2CLeaseAccounting G5UR2CHistoryAdmission"),
    **cases("axiom_navigation_mask_reuse_tests",
            "G5NavigationMaskReuse_progress G5NavigationMaskReuse_quota G5NavigationMaskReuse_safety "
            "G5NavigationMaskReuse_streaming G5NavigationMaskReuse_interleaved "
            "G5NavigationMaskReuse_filled-raster G5NavigationMaskRepair_repair-interleaved-raster "
            "G5NavigationMaskRepair_repair-reaper G5NavigationMaskRepair_repair-adoption"),
    **cases("axiom_mask_primitive_sharing_tests",
            "G5MaskPrimitiveSharing_identity G5MaskPrimitiveSharing_policy G5MaskPrimitiveSharing_superseded "
            "G5MaskPrimitiveSharing_reverse G5MaskPrimitiveSharing_cardinality G5MaskPrimitiveSharing_query"),
    **cases("axiom_render_cache_tests",
            "G5RenderCache G5BackgroundBatching G5LayerBounds G5OpaqueObjectLayers G5RetainedViewportEdge "
            "G5NavigationParentProbe G5ZoomInAfterInk G5DragPreviewZoomHandoff G5ZoomInAfterShape "
            "G5ConfirmedInkInsertNavigation G5DisjointMaskReplay G5AppendedStrokeNavigation "
            "G5TranslatedEdgeQueries G5MovingRegionalPreparation G5ForegroundOverRestoredNavigation "
            "G5ForegroundOverRestoredSource G5MovingPanMaskedInk G5LargeFrozenEraseNavigation "
            "G5IdleNavigationQuery G5MarqueeSceneReuse G5CanonicalPreparedCompatibility G5LiveEraseGpuMiss "
            "G5LiveEraseDpr G5EraseScratchDamage G5TranslatedV4Drag G5InkBodyMaskReuse G5RegionalMaskValidity "
            "G5MaskedNavigationProgress G5V4CoverageFallback G5MaskedCanonicalRecovery G5ErasedMixedNavigation "
            "G5RetainedZoomReentry G5MixedNavigationReentry"),
}

# These use a real Metal device, Ganesh completion, or the macOS host. Include
# the mixed-mode drivers here too so their Apple-only assertions still run.
APPLE = {
    "SDKAppleHost": "axiom_apple_host_tests",
    "NearHubAppleQualification": "axiom_nearhub_apple_qualification",
    "G5CpuContourReuse": "axiom_cpu_contour_reuse_tests",
    "G5HighDensityInsertedInk": "axiom_settled_zoom_start_tests",
    "G5SettledZoomStart": "axiom_settled_zoom_start_tests",
    "G5NavigationDisplayWorkavoidance": "axiom_navigation_display_workavoidance_tests",
    "G5GpuResourceRecovery": "axiom_gpu_resource_recovery_tests",
    "G5TemporaryRetirementWait": "axiom_temporary_retirement_wait_tests",
    "G5TemporaryRetirementSafety": "axiom_temporary_retirement_safety_tests",
    "G5TemporaryRetirementCompletion": "axiom_temporary_retirement_completion_tests",
    "G5CanonicalLatencyBodyMaterial": "axiom_canonical_latency_body_material_tests",
    "G5CrossframeHistoryRuntime": "axiom_crossframe_history_runtime_tests",
    "G5LongQueryPreparationRuntime": "axiom_long_query_preparation_runtime_tests",
    "G5ExactOwnerResidencyPixels": "axiom_exact_owner_residency_pixels",
    "G5PreparedBodyIndex": "axiom_prepared_body_index_tests",
    "G5RenderMemoryBudget": "axiom_render_memory_budget_tests",
    "G5UR2BExactBodySharing": "axiom_ur2b_exact_query_tests",
    "G5ImmediateEraseNavigation": "axiom_immediate_erase_navigation_tests",
    "G5EraseFeedbackFrame": "axiom_erase_feedback_frame_tests",
    "G5HiDpiPreviewLifecycle": "axiom_hidpi_preview_lifecycle_tests",
    "G5ProgressiveRuntimeProof": "axiom_progressive_proof_tests",
    **cases("axiom_transient_display_retry_tests",
            "G5TransientDisplayRetryPixels G5TransientDisplayContinuity G5TransientDisplayRecovery "
            "G5ObjectInteractionStaticOracle G5ObjectInteractionDenseMixed G5DesktopRenderBudgetArea "
            "G5TransientDisplayHandoff G5TransientDisplayHandoffInflight"),
    **cases("axiom_hidpi_material_preview_tests",
            "G5HiDpiMaterialPixels G5HiDpiMixedPreview G5HiDpiMaterialBudget"),
    **cases("axiom_native_pending_erase_tests",
            "G5NativePendingErase G5NativePendingEraseCold G5NativePendingEraseLowMemory G5NativePendingErasePayloadPressure"),
    **cases("axiom_canonical_prepared_body_tests",
            "G5CanonicalPreparedBody G5FountainEdgeCoverage G5CanonicalPreparedBodyPixels G5CanonicalPreparedWorkingSet"),
    **cases("axiom_ur2a_mask_isolation_tests",
            "G5UR2AMaskIsolationDirect G5UR2AMaskIsolationPrepared G5UR2AMaskIsolationBackdrop G5UR2AMaskIsolationLegacy"),
    **cases("axiom_ur2c_mask_history_tests",
            "G5UR2CHistoryPlanReuse G5UR2CHistoryInvalidation G5UR2CHistoryExactParity "
            "G5UR2CHistoryProgress G5UR2CHistoryProgressSafety"),
    **cases("axiom_mask_primitive_sharing_tests",
            "G5MaskPrimitiveSharing_GPU G5MaskPrimitiveSharing_renderer G5MaskPrimitiveSharing_strict-confirm"),
    **cases("axiom_navigation_mask_reuse_tests",
            "G5NavigationMaskReuse G5NavigationMaskReuse_upper G5NavigationMaskReuse_filled "
            "G5NavigationMaskReuse_brush G5NavigationMaskReuse_lifecycle G5NavigationMaskRepair_repair-interleaved"),
    **{"G5PostworkerRenderReuse-" + case: "axiom_postworker_render_reuse_tests" for case in
       ("canonical", "warm", "cold", "leases", "rotation", "preview-prefix", "preview-gles", "v1-erase")},
}


def configure(platform):
    """Keep qualification flags and objects out of the install/package build."""
    from tools.release.build_native_sdk import TARGETS, resolve_skia
    from tools.semantic.cmake_consumer import consumer_cmake_arguments

    if platform != sys.platform or platform not in ("win32", "darwin"):
        raise ValueError("G5 Skia platform mismatch")
    apple = platform == "darwin"
    semantic, target = TARGETS["macos-arm64" if apple else "windows-x64"]
    facts = json.loads(Path("out/ci-facts.json").read_bytes())
    if facts["target"] != semantic:
        raise ValueError("G5 Semantic target mismatch")
    env = facts["environment"]
    skia = resolve_skia(target, offline=not apple)
    directory = Path("out/g5-metal" if apple else "out/g5-headless")
    options = [
        "-DCMAKE_OSX_DEPLOYMENT_TARGET=15.0", "-DAXIOM_BUILD_NATIVE_SDK=ON", "-DAXIOM_ENABLE_NEARHUB_IMPORT=ON",
        "-DAXIOM_RENDER_BUILD_IMMEDIATE_ERASE_NAVIGATION_TESTS=ON",
        "-DAXIOM_RENDER_BUILD_ERASE_FEEDBACK_FRAME_TESTS=ON", "-DAXIOM_RENDER_BUILD_HIDPI_PREVIEW_TESTS=ON",
    ] if apple else ["-DCMAKE_MSVC_RUNTIME_LIBRARY=MultiThreaded", "-DAXIOM_CPU_PENDING_ERASE=ON"]
    subprocess.run([
        "cmake", "-S", ".", "-B", directory, "-G", "Ninja", "-DCMAKE_BUILD_TYPE=Release",
        "-DCMAKE_PROJECT_INCLUDE=" + Path("tools/ci/render_checks.cmake").resolve().as_posix(),
        "-DBUILD_TESTING=ON", "-DCANVAS_BUILD_RENDER=ON", "-DCANVAS_RENDER_BUILD_TESTS=ON",
        "-DAXIOM_BUILD_RUNTIME_QUALIFICATION=ON", "-DAXIOM_RENDER_BUILD_MASK_SHARING_TESTS=ON",
        "-DCANVAS_SEMANTIC_ENABLE_PROTOBUF=ON", "-DCANVAS_RENDER_ENABLE_SKIA_HEADLESS=ON",
        "-DCANVAS_SKIA_SDK_VARIANT=release", "-DCANVAS_SKIA_SDK_ROOT=" + skia.as_posix(),
        *consumer_cmake_arguments(Path(env["AXIOM_SEMANTIC_RUNTIME_ROOT"]), Path(env["AXIOM_PROTOC"])),
        *options,
    ], check=True)
    return directory
