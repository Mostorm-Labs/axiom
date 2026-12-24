import type {ScenePatch, SceneImportResult, AtomicSceneResult} from '../../../sdk/api/axiom.mjs';
export function proposedLanding(changes:ScenePatch[]):{x:number;y:number}|undefined;
export function committedLandings(changes:ScenePatch[],receipt:SceneImportResult|AtomicSceneResult):{x:number;y:number}[];
