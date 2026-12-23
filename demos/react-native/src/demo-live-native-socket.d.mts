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
