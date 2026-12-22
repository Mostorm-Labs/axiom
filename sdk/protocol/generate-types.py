#!/usr/bin/env python3
"""Generate TypeScript ProtoJSON types from the locked repository descriptors."""
import os, pathlib, subprocess, tempfile
root = pathlib.Path(__file__).resolve().parents[2]
proto = root / 'schema/axiom/v1/proto'

def fields(data):
    pos = 0
    def varint():
        nonlocal pos
        value = shift = 0
        while True:
            byte = data[pos]; pos += 1
            value |= (byte & 127) << shift
            if byte < 128: return value
            shift += 7
    while pos < len(data):
        tag = varint(); number, typ = tag >> 3, tag & 7
        if typ == 0: value = varint()
        elif typ == 2:
            n = varint(); value = data[pos:pos+n]; pos += n
        else: raise ValueError('unsupported descriptor wire type')
        yield number, value

def first(data, number, default=b''):
    return next((v for n, v in fields(data) if n == number), default)
def vals(data, number): return [v for n,v in fields(data) if n == number]
def text(data): return data.decode('utf-8')
def name(data): return text(first(data,1))
def typename(x): return text(x).removeprefix('.auditoryworks.axiom.v1.').replace('.', '_')
def camel(x):
    parts=x.split('_'); return parts[0]+''.join(p.title() for p in parts[1:])
scalar = {1:'number',2:'number',3:'Long',4:'Long',5:'number',6:'Long',7:'number',8:'boolean',9:'string',12:'Uint8Array',13:'number',15:'number',16:'Long',17:'number',18:'Long'}
lines = ["import type Long from 'long';", '// Generated from the Axiom descriptor; bytes are Uint8Array and 64-bit integers are Long.']
def enum(d, prefix):
    n=prefix+name(d); values=[str(first(v,2,0)) for v in vals(d,2)]
    lines.append('export type '+n+' = '+' | '.join(values)+';')
def message(d,prefix=''):
    n=prefix+name(d)
    lines.append('export interface '+n+' {')
    for f in vals(d,2):
        t=first(f,5,0); repeated=first(f,4,0)==3
        typ=scalar.get(t) or typename(first(f,6))
        prop=text(first(f,10)) or camel(name(f))
        lines.append('  '+prop+'?: '+typ+('[]' if repeated else '')+';')
    lines.append('}')
    for child in vals(d,3): message(child,n+'_')
    for child in vals(d,4): enum(child,n+'_')
with tempfile.TemporaryDirectory() as tmp:
    out=pathlib.Path(tmp)/'schema.pb'
    args=[os.environ['AXIOM_PROTOC'], '--proto_path='+str(proto), '--include_imports', '--descriptor_set_out='+str(out), 'auditoryworks/axiom/v1/operation.proto']
    subprocess.run(args,check=True)
    for file in vals(out.read_bytes(),1):
        if text(first(file,2))!='auditoryworks.axiom.v1': continue
        for e in vals(file,5): enum(e,'')
        for m in vals(file,4): message(m)
(pathlib.Path(os.environ.get("AXIOM_TYPES_OUTPUT",str(root/"sdk/protocol/schema.d.mts")))).write_text('\n'.join(lines)+'\n')
