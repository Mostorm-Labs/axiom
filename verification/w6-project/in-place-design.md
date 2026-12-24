# In-place project save: scope decision required

Axis owns file persistence; the Runtime owns canonical document mutations.
The W5 Headless owner already serializes Runtime writes and records `pending`
before dispatch. The current POSIX project-file adapter can create a new name
atomically without replacing an existing file. It does not grant an exclusive
lease over an arbitrary original file.

On the tested macOS host, `flock(2)` is advisory: a process which does not take
the lock can still write. `renameatx_np` offers an atomic exchange and an
exclusive create, but no operation that atomically replaces a name only if its
current inode and bytes still match a supplied precondition. A hash/stat check
followed by rename therefore has a race. Exchanging first and attempting a
rollback also cannot guarantee that another external writer did not update the
name during rollback. Calling either sequence conflict-safe for arbitrary
writers would overstate its guarantee.

## Concrete managed-only option

The trusted host would explicitly opt a physical project directory and source
name into a single-writer protocol. Every participating writer, including the
Web/CLI/MCP adapter, would route through the same W5 owner and hold the same
kernel-backed directory lease for the entire edit session. A project imported
from outside that scope would remain read-only at its original path and could
be saved as a new no-replace copy; there would be no implicit upgrade of its
authorization to in-place replacement.

The owner would retain the exact source name, directory identity and content
hash from open. Save would fence input and drain accepted writes, capture the
full Snapshot and resources, record a durable pending file-write marker,
re-read and compare the source, fsync a same-directory temporary file, replace
the source while holding the lease, fsync the directory, and only then record
the new clean source fingerprint. A source changed before the comparison would
return `PROJECT_FILE_CHANGED` without replacing it. A crash or lost response
after the pending marker would block automatic recovery and replay until a
human reconciles the source and retained checkpoint. The existing no-replace
save-as path remains separate.

Acceptance would cover two cooperating writers, a source changed by an
external tool before the save comparison, a source replaced or symlinked
before save, interrupted staging, interruption after replacement, stale basis,
revocation and restart. These tests would establish the managed protocol and
its explicitly bounded assumptions; they cannot establish safety against an
uncooperative writer racing between the comparison and replacement. The host
must be able to assert exclusive control of all writers for that guarantee.

The alternative is to keep rejecting in-place replacement for arbitrary files
and offer only no-replace save-as. That preserves originals but leaves the
requested in-place workflow incomplete. A scope decision is required before
implementing either policy as satisfying W6.
