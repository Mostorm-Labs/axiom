import type {DynamicFont, FontRestoreResult, Id128, LoadedFont, ControllerFonts} from '../axiom.mjs';

type ReportProgress = (loadedBytes:number,totalBytes:number|null)=>void;
export type FontAssetLoader = (path:string, expectedBytes:number, reportProgress:ReportProgress) => Promise<Uint8Array>;

interface FontAsset extends LoadedFont {
  path:string|null; sha256:string; byteLength:number; fallback:Id128|null;
}
interface FontPlan {requested:LoadedFont|null; pending:FontAsset[]; failed:FontRestoreResult['failed'];}
export type FontAssetSource = (asset:FontAsset) => {
  key:string; read(report:ReportProgress):Promise<Uint8Array>;
};
export function fontAssetSource(baseURL?:string|URL, loader?:FontAssetLoader):FontAssetSource;
export function createManagedFonts(options:{
  list():readonly DynamicFont[] | Promise<readonly DynamicFont[]>;
  plan(key?:string):FontPlan|Promise<FontPlan>;
  bind(fontId:Id128,bytes?:Uint8Array):boolean|Promise<boolean>;
  source:FontAssetSource; isOpen():boolean;
  onObserverError(error:unknown):void;
}):{list:()=>readonly DynamicFont[]|Promise<readonly DynamicFont[]>;load:ControllerFonts['load']};
