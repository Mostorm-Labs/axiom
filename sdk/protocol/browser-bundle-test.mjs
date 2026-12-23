import {Operation} from '@mostorm/axiom-protocol';
try {
 let b=new Uint8Array(await(await fetch('./kind_10.bin')).arrayBuffer()),op=Operation.decode(b);
 if(typeof op.payload.addStroke.object.content.vectorStroke.stroke.deterministicSeed.toString!=='function')throw Error('missing Long');
 const LongClass=op.payload.addStroke.object.content.vectorStroke.stroke.deterministicSeed.constructor;
 op.payload.addStroke.object.content.vectorStroke.stroke.deterministicSeed=LongClass.fromString('18446744073709551615',true);
 if(Operation.decode(Operation.encode(op)).payload.addStroke.object.content.vectorStroke.stroke.deterministicSeed.toString()!=='18446744073709551615')throw Error('precision loss');
 document.body.textContent='PASS: bundled bare import and 64-bit';
}catch(e){document.body.textContent='FAIL: '+(e.stack||e)}
