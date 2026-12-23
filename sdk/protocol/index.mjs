import protobuf from 'protobufjs';
import schema from './schema.mjs';
if (!protobuf.util.Long) throw new Error('protobuf.js requires Long support for lossless 64-bit values');
const root=protobuf.Root.fromJSON(schema).resolveAll();
const type=root.lookupType('auditoryworks.axiom.v1.Operation');
const LIMIT=32*1024*1024;
const retained=new WeakMap();
function capture(t,obj,out) {
  if (!obj || typeof obj!=='object') return;
  if (obj.$unknowns?.length) out.set(obj,obj.$unknowns.map(x=>Uint8Array.from(x)));
  for(const field of t.fieldsArray) {
    if(!(field.resolvedType instanceof protobuf.Type))continue;
    const value=obj[field.name];if(value==null)continue;
    if(field.repeated) for(const item of value)capture(field.resolvedType,item,out);
    else capture(field.resolvedType,value,out);
  }
}
function checkRetained(value) {
  const expected=retained.get(value);if(!expected)return;
  const actual=new Map();capture(type,value,actual);
  for(const [object,unknown] of expected) {
    const current=actual.get(object);
    if (!current || current.length!==unknown.length || current.some((x,i)=>x.length!==unknown[i].length || x.some((b,j)=>b!==unknown[i][j]))) throw new Error('UNKNOWN_FIELDS_REMOVED_OR_CHANGED');
  }
}
function rejectAmbiguous(t,obj) {
  if (!obj || typeof obj!=='object') return;
  const known=new Set(t.fieldsArray.map(field=>field.name));
  for(const key of Object.getOwnPropertyNames(obj)) if(key!=='$unknowns' && !known.has(key))throw new Error('UNKNOWN_OBJECT_FIELD: '+key);
  if (t.oneofsArray.length && obj.$unknowns?.length) throw new Error('UNKNOWN_ONEOF_OR_FIELD: forward original bytes unchanged');
  for (const group of t.oneofsArray) if (group.oneof.filter(name=>Object.hasOwn(obj,name) && obj[name]!=null).length>1) throw new Error('AMBIGUOUS_ONEOF');
  for(const field of t.fieldsArray) {
    const value=obj[field.name];if(value==null)continue;
    if(Object.hasOwn(obj,field.name)) {
      const values=field.repeated?value:[value];
      if(field.repeated && !Array.isArray(values))throw new TypeError('expected repeated field array');
      for(const v of values) {
        if(field.type==='bytes' && !(v instanceof Uint8Array))throw new TypeError('bytes field requires Uint8Array');
        if(['int64','uint64','sint64','fixed64','sfixed64'].includes(field.type)) {
          if(typeof v==='number') {if(!Number.isSafeInteger(v) || (['uint64','fixed64'].includes(field.type) && v<0))throw new RangeError('unsafe 64-bit integer');}
          else if(!protobuf.util.Long.isLong(v) || (['uint64','fixed64'].includes(field.type) && !v.unsigned && v.isNegative()) || (!['uint64','fixed64'].includes(field.type) && v.unsigned && v.high<0))throw new RangeError('invalid 64-bit Long');
        }
        if(['uint32','fixed32'].includes(field.type) && (!Number.isInteger(v) || v<0 || v>4294967295))throw new RangeError('invalid unsigned 32-bit integer');
        if(['int32','sint32','sfixed32'].includes(field.type) && (!Number.isInteger(v) || v< -2147483648 || v>2147483647))throw new RangeError('invalid signed 32-bit integer');
      }
    }
    if(!(field.resolvedType instanceof protobuf.Type))continue;
    if(field.repeated) for(const item of value)rejectAmbiguous(field.resolvedType,item);
    else rejectAmbiguous(field.resolvedType,value);
  }
}
export const Operation=Object.freeze({
 decode(bytes) {
  if(!(bytes instanceof Uint8Array))throw new TypeError('Operation bytes must be Uint8Array');
  if(bytes.byteLength>LIMIT)throw new RangeError('Operation exceeds 32 MiB');
  const reader=protobuf.Reader.create(Uint8Array.from(bytes));reader.discardUnknown=false;
  const value=type.decode(reader), unknown=new Map();capture(type,value,unknown);retained.set(value,unknown);return value;
 },
 encode(value) {
  if(!value || typeof value!=='object')throw new TypeError('Operation object required');
  if(!retained.has(value))throw new Error('DECODED_OPERATION_REQUIRED');
  checkRetained(value);rejectAmbiguous(type,value);
  const bytes=type.encode(value).finish();if(bytes.length>LIMIT)throw new RangeError('Operation exceeds 32 MiB');return bytes;
 }
});
