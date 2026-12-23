export type DemoLivePhase = 'unavailable'|'off'|'confirm'|'paired'|'authorized'|'disconnected'|'stopping'|'error';
export type DemoLiveState = Readonly<{phase:DemoLivePhase;fingerprint?:string;busy:boolean}>;
export interface DemoLiveAdapter {
  checkSecurity():Promise<{verifiedTls:boolean;protectedPrivateKey:boolean;durableGrants:boolean;
    perBoardEnforcement:boolean;noReplay:boolean;loopbackOnly:boolean}>;
  beginPairing():Promise<{fingerprint:string;token:unknown}>;
  confirmPairing(token:unknown):Promise<void>;
  grantBoard(board:unknown):Promise<void>;
  revokeBoard(board:unknown):Promise<void>;
  revokeDevice():Promise<void>;
  stop():Promise<void>;
  subscribe?(listener:(state:string)=>void):()=>void;
}
export interface DemoLiveControl {
  readonly state:DemoLiveState;
  begin():Promise<void>;confirm():Promise<void>;grant():Promise<void>;revokeBoard():Promise<void>;
  revokeDevice():Promise<void>;stop():Promise<void>;
}
export function createDemoLiveControl(adapter:DemoLiveAdapter|null,board:unknown,
  onChange?:(state:DemoLiveState)=>void):DemoLiveControl;
