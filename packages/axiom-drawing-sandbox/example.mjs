// Host supplies an already registered target and its authorized W1 client.
import {runDrawingScript} from './index.mjs';
const shape=(id,x)=>({id,kind:'shape',shape:'rectangle',transform:[1,0,0,1,x,30],width:100,height:70,
  style:{fill:[0.9,0.8,0.2,1],stroke:[0,0,0,1],fillEnabled:true,strokeEnabled:true,strokeWidth:4,opacity:1}});
export const exampleScript=JSON.stringify({version:1,steps:[
  {op:'read'}, {op:'patch',changes:{$param:'changes'}}, {op:'read'}, {op:'preview'}
]});
export const exampleParams=JSON.stringify({changes:[
  {action:'add',after:shape('10000000000000000000000000000001',40)},
  {action:'add',after:shape('10000000000000000000000000000002',180)}
]});
export const runExample=(client,target)=>runDrawingScript({client,target,script:exampleScript,params:exampleParams});

// `before` values come from an explicit authorized read and name only the
// objects the caller intends to edit. A fresh script read still fences the
// subsequent patch; stale before values are rejected by the Runtime.
export function translationExample(objects,dx,dy) {
  const changes=objects.map(before=>({action:'update',before,after:{...before,
    transform:[...before.transform.slice(0,4),before.transform[4]+dx,before.transform[5]+dy]}}));
  return {script:JSON.stringify({version:1,steps:[{op:'read'},{op:'patch',changes:{$param:'changes'}},{op:'read'},{op:'preview'}]}),params:JSON.stringify({changes})};
}

// Integration example only: provide W7's actual planFlow function and Scene
// before values from an authorized read. The host independently establishes
// that children are direct children of the supplied Frame in world coordinates.
export function createFlowAdapter(planFlow,objects) {
  const byId=new Map(objects.map(object=>[object.id,object]));
  return async requestJson=>{
    const request=JSON.parse(requestJson), children=request.children;
    if (!Array.isArray(children) || new Set(children.map(x=>x.id)).size!==children.length) throw Error('INVALID_LAYOUT_REQUEST');
    const plan=planFlow(request);
    if (!Array.isArray(plan) || plan.length!==children.length) throw Error('INVALID_LAYOUT_PLAN');
    const expected=new Set(children.map(x=>x.id)),seen=new Set();
    const changes=plan.map(({id,matrix})=>{
      const before=byId.get(id);
      if (!expected.has(id) || seen.has(id) || !before || !Array.isArray(matrix) || matrix.length!==6 ||
          !matrix.every(Number.isFinite) || matrix[0]!==1 || matrix[1]!==0 || matrix[2]!==0 || matrix[3]!==1 ||
          !Array.isArray(before.transform) || before.transform.length!==6 || !before.transform.every(Number.isFinite)) throw Error('INVALID_LAYOUT_PLAN');
      seen.add(id);
      const transform=before.transform.slice();transform[4]+=matrix[4];transform[5]+=matrix[5];
      return {action:'update',before,after:{...before,transform}};
    });
    return JSON.stringify(changes);
  };
}
