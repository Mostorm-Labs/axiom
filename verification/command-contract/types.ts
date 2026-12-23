import type { DraftRevision, LiveBasis, LivePatchParams, PatchBoardParams } from '../../tools/command-contract/generated/command-types.js';
declare const revision: DraftRevision;
declare const basis: LiveBasis;
const draft: PatchBoardParams = { revision, changes: [] };
const live: LivePatchParams = { target: { sessionId: 's', canvasId: 'c', connectionId: 'i' }, basis, changes: [] };
// @ts-expect-error draft revisions and live bases cannot be interchanged
const invalid: LiveBasis = revision;
void [draft, live, invalid];
