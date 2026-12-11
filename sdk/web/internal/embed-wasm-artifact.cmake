file(SIZE "${WASM_FILE}" decoded_bytes)
file(SHA256 "${WASM_FILE}" sha256)
file(APPEND "${WASM_LOADER}"
  "\nexport const wasmArtifact = Object.freeze({decodedBytes: ${decoded_bytes}, sha256: '${sha256}'});\n")
