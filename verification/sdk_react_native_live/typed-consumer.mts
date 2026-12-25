import {createNativeController, type AtomicSceneResult, type Controller, type NativeController, type RuntimeState} from '@mostorm/axiom-react-native';

// This public root import must expose an asynchronous native state read.
type AsyncState = ReturnType<NativeController['readState']>;
type Equal<A, B> = (<T>() => T extends A ? 1 : 2) extends (<T>() => T extends B ? 1 : 2) ? true : false;
type Assert<T extends true> = T;
export type NativeReadStateIsPromise = Assert<Equal<AsyncState, Promise<RuntimeState>>>;
export type NativeAtomicResultIsPromise = Assert<Equal<ReturnType<NativeController['applyScenePatchAtomic']>, Promise<AtomicSceneResult>>>;
// @ts-expect-error A Promise does not synchronously expose the state generation.
type NoSynchronousGeneration = AsyncState['generation'];

// The host owns mounting and persistence. Unmount the first view before close,
// then bind the restored controller before requesting its state.
export async function importAndReload(
  controller: NativeController,
  page: Uint8Array,
  detach: (controller: NativeController) => Promise<void>,
  attach: (controller: NativeController) => Promise<void>,
) {
  const report = await controller.importLegacyJson(page);
  const common: Controller = controller; // Preserve the existing shared contract.
  const state: RuntimeState = await common.readState();
  const basis = await controller.readSceneBasis();
  const atomic: AtomicSceneResult = await controller.importSceneJsonAtomic({version:1, objects:[]}, {basis});
  void atomic;
  const frontier = [8, 1, 16, 1, 24, 1];
  const snapshot = await controller.captureSnapshot({
    generation: state.generation, documentRevision: '1', recoveryFrontier: frontier,
  });
  const metadata = {documentRevision: '1', recoveryFrontier: frontier,
    checkpointDigest: snapshot.checkpointDigest, resourceBinding: '1'};
  // A real host persists snapshot.bytes, metadata and any referenced resources
  // atomically and reads them back before reopening.
  await detach(controller);
  await controller.close();
  const restored = await createNativeController({
    documentId: state.documentId, permission: 'localSingleUser',
    restore: {bytes: snapshot.bytes, metadata},
  });
  await attach(restored);
  const reloaded: RuntimeState = await restored.readState();
  return {report, state, reloaded, restored};
}
