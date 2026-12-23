import type {Controller} from '../../../sdk/api/axiom.mjs';
export interface VerifiedLiveSocket {
  readonly readyState:number;
  onopen:(()=>void)|null;onclose:(()=>void)|null;onerror:(()=>void)|null;
  onmessage:((event:{data:unknown})=>void)|null;
  send(value:string):void;close():void;
}
export interface TrustedDemoAgent {
  readonly state:string;
  readonly target:{sessionId:string;canvasId:string;connectionId:string}|null;
  start():Promise<void>;stop():void;
}
export function createTrustedDemoAgent(options:{controller:Controller;sessionId:string;canvasId:string;
  newId:()=>string;openVerifiedSocket:()=>Promise<VerifiedLiveSocket>;onState?:(state:string)=>void;
  registrationTimeoutMs?:number}):TrustedDemoAgent;
