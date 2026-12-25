import type {Controller} from '../../../sdk/api/axiom.mjs';
import type {NativeLiveTransport} from './demo-live-native-socket.mjs';
import type {DemoLiveAdapter} from './demo-live-control.mjs';
export function createMountedLiveAdapter(options:{native:NativeLiveTransport & {capabilities():Promise<string>};
  security:{inspectClientCertificate(fingerprint:string):Promise<boolean>};
  store:{acquire():Promise<void>;release():Promise<void>;load():Promise<string>;save(value:string):Promise<void>};
  controller:Controller;clientFingerprint:string;serverFingerprint:string;port:number}):DemoLiveAdapter;
