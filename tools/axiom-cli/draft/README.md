# Native MCP file drafts

File mode is explicitly granted at startup with an existing absolute directory,
a source name and, optionally, a different output name. Names must match
`[A-Za-z0-9_-]+\.axiom\.json`. Calls cannot choose paths. Without a grant,
the original in-memory tools remain available; file operations fail closed.

The eight file/draft tools follow the TypeScript file-mode request and result
shapes. `open_board` returns a session revision and SHA-256 of the exact source
bytes. `query_board` returns the scene directly. `check_source` reads and
validates the current source, then compares its bytes; it is not a lease or
permission to replace the source. `save_as` requires the current revision and
the separately granted output. `render_draft` is an additional native tool.

The canonicalized directory identity is checked for every operation. Reads
reject symlinks, Windows reparse points, non-regular files and files over 8 MiB,
and compare identity, size and modification metadata before and after reading.
Concurrent writes can still evade detection on some filesystems; use a directory and files not being
modified by untrusted processes. Creation writes and synchronizes a temporary
file in the granted directory, then publishes with an exclusive hard link on
POSIX or a handle-relative no-replace rename on Windows.
Existing output names, including symlinks, are never replaced. The temporary
name is removed on ordinary failures; abrupt termination can leave it behind.
Success does not promise crash durability because the directory is not fsynced.
An interrupted request may have published its output: inspect it before retrying.
An actor with write access to the granted directory can interfere with entries;
the grant is not a defense against such an actor.

`test_files.cpp` checks grants, versions, modification, conflicts, symlinks,
limits, failed writes and directory replacement. It uses temporary synthetic
files and the repository's SHA-256 implementation; it needs the same locked
JSON headers and core source as the CLI.
