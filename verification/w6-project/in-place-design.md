# Managed in-place project save

Axis owns file persistence; Runtime owns canonical document mutations. An
ordinary `.axiom` file is an external source, never a managed identity. The W5
owner explicitly imports a complete project into its locked private directory,
assigns a random managed ID and records its document ID, revision and content
hash in the durable checkpoint store. The managed name is fixed inside that
store. All participating writers must use the same W5 owner; merely having a
path or taking an advisory `flock` does not create this identity.
An independently started cooperating owner reports `OWNER_BUSY` while the
existing owner holds the store lease.

A save requires the current owner's transient lease and exact managed ID,
document ID, saved revision and hash. The lease rotates on authorization and is
invalidated by revocation, handoff, process exit or host failure. W5 serializes
writes, persists a pending marker before file publication, checks the source,
fsyncs a same-directory candidate, replaces the managed file and fsyncs its
directory before writing a clean checkpoint. Stale tokens and versions reject;
a failed or uncertain publication leaves the store blocked for manual
reconciliation and is never automatically replayed. No-replace save-as of an
external source remains a separate operation. The explicit import never replaces
an existing managed destination or the external original.

Fencing blocks new dispatch immediately; a save already dispatched cannot be
recalled. Durable revocation and handoff drain that admitted work before
granting another writer. If its response is lost or the grant is withdrawn
while it is in flight, the caller must treat the outcome as unknown and
reconcile instead of replaying it.

The trusted stdin administrator can import, obtain and use a lease. MCP exposes
only non-secret identity/version data and routes save through the active W5
lease with per-client write authorization and fresh project basis. The opt-in
CLI source host obtains a fresh W5 lease per process and requires the caller's
expected managed stamp before editing. The independent Web Demo opens external
files as independent boards and saves copies. An opt-in paired W5 page provides
managed handoff, bounded editing and save without exposing its lease or paths;
see `packages/axiom-mcp/headless/README.md` for pairing and recovery.

On macOS `flock` is advisory and a hash/stat check followed by rename is not an
atomic conditional replacement against uncooperative external writers. The
in-place guarantee therefore depends on the trusted host controlling every
writer; hostile processes under the same account and uncooperative writes racing
between the check and replacement are outside the guarantee. Failure injection
exercises interruption before and after publication; it is not a physical
power-loss or filesystem durability qualification.
