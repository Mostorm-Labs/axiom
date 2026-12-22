import {Operation,type Operation as OperationMessage} from '@mostorm/axiom-protocol';
import type Long from 'long';
const input=new Uint8Array();const operation:OperationMessage=Operation.decode(input);
const item=operation.payload?.setObjectSize?.items?.[0];if(item)item.width=100;
const id:Uint8Array|undefined=operation.documentId?.value;
const n:Long|undefined=operation.payload?.updateResourceManifest?.expectedManifestRevision;
const output:Uint8Array=Operation.encode(operation);void [id,n,output];
