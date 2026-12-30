# Internal render memory profiles

The ordinary SkiaRenderer uses the existing RenderCacheOptions,
ResourceBudgetManager and GPU retirement owner. Web and native builds default to
the same `STANDARD` profile with a 512 MiB optional cache, 1536 MiB shared
derived resources and 64 MiB per cache entry. Each renderer charges work on
demand. At 1024 MiB, the owner can reclaim unused proofs, indices and geometry.
Active leases and in-flight GPU work retain their completion requirements.

The explicit legacy profiles `AXIOM_RENDER_MEMORY_PROFILE=DESKTOP` and
`CONSERVATIVE` keep 256/512/64 and 32/96/8 MiB respectively.
The internal overrides `AXIOM_RENDER_CACHE_MIB`,
`AXIOM_RENDER_SHARED_MIB` and `AXIOM_RENDER_ENTRY_MIB` accept integers 1–4096,
with entry <= cache <= shared. Existing explicit 32/96 builds keep those values.
When entry is absent its profile default is clamped to the effective cache limit.
Explicitly inconsistent overrides fail configuration. Existing CMake cache values
persist. To update an existing build to the current defaults, configure with
`-DAXIOM_RENDER_MEMORY_PROFILE=STANDARD -DAXIOM_RENDER_CACHE_MIB=512`
and `-DAXIOM_RENDER_SHARED_MIB=1536 -DAXIOM_RENDER_ENTRY_MIB=64` or use a fresh
build directory.

Explicitly constructed RenderCacheOptions retain their conservative defaults.
Tests and tools can still set lower quotas. The normal renderer applies all three
configured limits. Consumer JS/DLL APIs have no new budget fields.

The larger working set permits two full viewport RGBA layers at desktop DPR2.
It does not change object eligibility for static reuse, geometry, AA, masks,
preparation work limits, receipt rules or GPU completion. Leases remain charged
until actual GPU completion. Unaffordable work retains its existing retry policy.
Old 32/96/8 evidence and Demo 4316 stay frozen and are not reclassified.
