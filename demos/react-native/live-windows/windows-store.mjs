// AxiomDemoPairingStore is a Demo-only RN Windows native module backed by
// Windows Credential Manager. The snapshot contains grants, never private keys.
export function createWindowsPairingStore(native) {
  if (!native || typeof native.load !== 'function' || typeof native.save !== 'function')
    throw new Error('PAIRING_STORE_UNAVAILABLE');
  return Object.freeze({
    async load() { return JSON.parse(await native.load()); },
    async save(snapshot) { await native.save(JSON.stringify(snapshot)); },
  });
}
