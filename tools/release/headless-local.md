# Local W5 project host candidate

This opt-in macOS arm64 or Windows x64 development candidate combines the existing W5
exclusive owner with the Native SDK. It requires Node 22.14 or newer, Python 3,
an independently installed matching Native SDK, and private storage.
It is not a public SDK export, a production package, or a default MCP entry.
Linux remains unqualified. The regular TypeScript MCP,
Native CLI, Gateway and Web entry points remain separate.

Verify the tarball against a checksum obtained from a trusted source before
installing. In an isolated npm project, install this tarball along with its
declared npm dependencies, then verify the installed files using the expected
revision and SDK version supplied independently:

```sh
python3 node_modules/@mostorm/axiom-headless-local/bin/verify.py \
  node_modules/@mostorm/axiom-headless-local --revision EXPECTED_40_HEX_REVISION \
  --sdk-version EXPECTED_X.Y.Z.BUILD
node_modules/.bin/axiom-headless
```

On Windows, add `--platform windows-x64` to the verifier. Use a trusted
64-bit CPython 3.12.10 or newer as `python3.exe` on a restricted PATH with
the interpreter runtime, Node and Windows system directories. Put the matching
Native SDK's `assets/icudtl.dat` beside this private host executable and pass
the absolute installed `bin/axiom.dll` path. Create each new store and project
directory with CPython `os.mkdir(path, 0o700)` on a fixed local NTFS volume.
The process user must own the directory and its files. Only that user, OWNER
RIGHTS, SYSTEM and local Administrators may have allow entries. Network shares,
links, reparse points and independently writing processes are unsupported.
Keep the package, interpreter and DLL in trusted installation directories.

The manifest and checksum detect changed bytes only when the expected identity
and checksum come from a trusted channel; they are not signatures. The process
accepts newline-delimited administrative JSON on private stdin and responds on
stdout. Follow `packages/axiom-mcp/headless/README.md` inside the installed
package for exact configuration, authorization, gateway and W5 lifecycle.
Supply an absolute matching Native SDK library and an empty, private 0700 store.
Credentials and leases belong on the trusted stdin channel, not in arguments,
logs, or browser URLs. For an empty store `createProject` opens the Runtime and
checkpoints an empty document; `authorize:true` explicitly grants the existing
headless agent. `importManaged` creates a managed identity. `saveProjectAs`
publishes an AXMB `.axiom` copy under an explicitly granted directory and never
replaces an existing name. File publication is separate from an MCP draft or a
Runtime commit. A pending or unknown write requires fencing the old writer and
inspecting the store and output; never automatically replay it or remove a
recovery marker to force rollback.

The optional paired Web page needs a separately installed, matching complete Web
SDK. The bundled Web modules support the local Agent; they do not include WASM
and are not a replacement for the published Web SDK. A clean stop is required
before changing versions. Check the old reader supports the document and its
resources, retain the store and any recovery marker, and obtain fresh leases
and basis values after restarting. Installation does not itself prove upgrade,
rollback, cross-application editing, or power-loss durability.
