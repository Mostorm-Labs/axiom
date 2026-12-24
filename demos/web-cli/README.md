# Web CLI Playground

This independent browser entry point uses the W1 public Web SDK command client
and the W0 0.1.0 Live vocabulary. It needs no native CLI, MCP server, or network
service at runtime. The SDK owns each document and Runtime; the Playground owns
only local routes, visible command grants and a one-use read basis. Board names
are local UI labels, not credentials. These controls grant access to this command
client only; they do not implement authenticated remote policy, pairing, or
persistent authorization. The board surface is the local user's SDK surface.

W1 is a prerequisite. The PR 217 baseline includes its Web command client via
commit `5bee788e8`. Use a complete matching SDK built from W1 implementation commit
`e177b58213f4a13fd523e1527ef10d97a5f80f1c` (evidence commit `b7ac3de2e0ca3f3cd65f21253f876561eb857aad`),
or a subsequently integrated compatible SDK. The build must include
`createWebCommandClient`, its matching JS, WASM, Worker modules, declarations
and resources. Do not mix assets from builds. The browser fetches only from the
local staged SDK; Python stages and serves files, but is not a CLI or service
dependency of the browser once they are hosted.

```sh
python3 demos/web-cli/serve.py --web-sdk /absolute/path/to/w1-build/sdk/web
# Open http://127.0.0.1:4187/ and Ctrl+C to stop.
```

The server is intentionally loopback-only for this task. It copies the complete
SDK into a temporary directory and removes it on normal shutdown. Loopback is a
browser secure context. Each page starts fresh in-memory boards; closing the page
does not save them. Check Read and Write on a board, click **Load example**, and
run it. Use **Help**, Tab completion, Up/Down command history, or Ctrl/Command
Enter to run. Commands are one per line; JSON values must be on the same line.
The example adds a shape, reads it back and previews it. `export scene` downloads
the current Scene JSON; `export png` downloads a fresh image. Both require read
access. There is no shell execution or evaluation of user-supplied scripts.

`read` captures a full opaque W1 basis. Selection, grant changes and any write
discard it. Incremental `patch` and `import` can commit a prefix; inspect every
result, failure and `remainingFrom`. `atomic` requires the advertised capability
and never falls back. A rejected or thrown dispatched write may have committed;
the batch stops, and the user must explicitly read and reconcile before another
write. A read does not prove an earlier in-flight write has stopped. A Runtime
commit is not a presentation, storage or cloud acknowledgement. `targets` only
lists the two Playground-owned local routes; it does not discover external boards.

See [verification results and Windows handoff](../../verification/web-cli/RESULTS.md).
