import type {Runtime, OverlayResult} from '../../sdk/web/axiom.mjs';
declare const runtime: Runtime;
const layer=runtime.overlays.createLayer();
const result:OverlayResult=layer.set({type:'cursor',id:'x',color:'#112233',position:{x:1,y:2},label:'Hi'});
layer.set({type:'highlight',id:'x',color:'#112233',ids:['00000000000000000000000000000001']});
layer.set({type:'bounds',id:'x',color:'#112233',bounds:{left:0,top:0,right:1,bottom:1}});
// @ts-expect-error cursor position is required
layer.set({type:'cursor',id:'x',color:'#112233'});
// @ts-expect-error unknown overlay type
layer.set({type:'unknown',id:'x',color:'#112233'});
void result;
