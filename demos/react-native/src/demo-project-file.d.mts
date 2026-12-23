import type {Controller} from '../../../sdk/api/axiom.mjs';
export interface DemoProject {
  manifest: {documentId:string;documentRevision:string;generation:string;recoveryFrontier:number[];checkpointDigest:number[]};
  snapshot: Uint8Array;
  blobs: Map<string, Uint8Array>;
}
export function readDemoProject(bytes:Uint8Array):DemoProject;
export function prepareDemoProject(controller:Controller, project:DemoProject):Promise<number>;
