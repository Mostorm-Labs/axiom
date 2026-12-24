import type {VerifiedLiveSocket} from './demo-live-trusted.mjs';
export interface NativeLiveTransport {
  newId():Promise<string>;
  open(token:string,clientFingerprint:string,serverFingerprint:string,port:number):Promise<string>;
  receive(token:string):Promise<string>;
  send(token:string,value:string):Promise<void>;
  close(token:string):Promise<void>;
}
export function createNativeSocketFactory(native:NativeLiveTransport,options:{clientFingerprint:string;
  serverFingerprint:string;port:number}):{open():Promise<VerifiedLiveSocket>;cancel():void;shutdown():Promise<void>};
export interface NativeLoopbackTransport extends Omit<NativeLiveTransport, 'open'> {
  openLocal(token:string):Promise<string>;
  readLocalCredential():Promise<string>;
}
export function createLoopbackSocketFactory(native:NativeLoopbackTransport): {
  open():Promise<VerifiedLiveSocket>; cancel():void; shutdown():Promise<void>;
};
