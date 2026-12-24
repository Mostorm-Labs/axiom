import type {ScenePatch, SceneImportResult, AtomicSceneResult} from '../../../sdk/api/axiom.mjs';
export function committedLandings(changes:ScenePatch[],receipt:SceneImportResult|AtomicSceneResult):{x:number;y:number}[];
