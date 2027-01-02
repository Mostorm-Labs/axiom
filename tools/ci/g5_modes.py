"""Independent G5 execution contract. Do not derive modes from CTest registration.

A test name and executable can survive when its scenario is changed. Specify
even the no-argument modes, argument order and output paths.
"""

CPU = {
    "G5GeometryChunkLocality": (),
    "G5GpuRetirementContract": (),
    "G5MixedIndependentInkInsert": ("--insert",),
    "G5ObjectInteractionLayoutIdentity": (),
    "G5RenderDamage": (),
    "G5SharedSceneIndex": ("--index",),
    "G5SharedScenePayload": ("--payload",),
    "G5SharedSceneReaders": ("--readers",),
    "G5SharedSceneSnapshot": ("--snapshot",),
    "G5TileWork": (),
    "G5UR2CAtomicRecovery": ("--atomic",),
    "G5UR2CMaskOnlyScene": (),
    "G5UR2CMixedMaskScene": ("--mixed",),
}

BOTH = {
    "G5IncrementalEraseDamage": (),
    "G5CpuContourReuse": ("--core",),
    "G5PreparedBodyIndexCore": ("--core",),
    "G5RenderMemoryBudget": (),
    "G5TemporaryRetirementSafetyRaster": ("--raster",),
    "G5MaskPrimitiveSharing_lifetime": ("lifetime",),
    "G5NavigationMaskReuse_filled-core": ("--filled-core",),
    "G5NavigationMaskRepair_repair-interleaved-core": ("--repair-interleaved-core",),
    "G5NavigationMaskRepair_repair-adoption": ("--repair-adoption",),
    "G5NavigationMaskRepair_repair-reaper": ("--repair-reaper",),
}

RASTER = {
    "G5CpuLocalExactCornerContact": ("{out}/cpu-local-corner-contact.json", "--corner-contact"),
    "G5CpuLocalExactIdentity": ("{out}/cpu-local-identity.json",),
}

METAL = {
    "SDKAppleHost": (),
    "NearHubAppleQualification": (),
    "G5TemporaryRetirementSafety": ("{out}/temporary-retirement-safety.json",),
    "G5CanonicalLatencyBodyCore": ("--core",),
    "G5PostworkerRenderReuse-leases-core": ("leases", "{out}/render-reuse-leases-core.json", "--core"),
    "G5PostworkerRenderReuse-warm-core": ("warm", "{out}/render-reuse-warm-core.json", "--core"),
}

SUITES = {"linux": CPU, "windows": {**CPU, **BOTH, **RASTER}, "apple": {**BOTH, **METAL}}


def require_suite(name, drivers):
    expected = SUITES[name].keys()
    if drivers.keys() != expected:
        raise ValueError(f"Unexpected G5 {name} inventory, missing {sorted(expected - drivers.keys())}, "
                         f"extra {sorted(drivers.keys() - expected)}")
    return drivers


def arguments(directory, names):
    # CI always configures these single-configuration graphs from the checkout.
    out = (directory.resolve() / "runtime" / "render").as_posix()
    modes = {**CPU, **BOTH, **RASTER, **METAL}
    return {name: [arg.format(out=out) for arg in modes[name]] for name in names if name in modes}
