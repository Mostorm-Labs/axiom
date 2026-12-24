// Source-profile layout planning. The caller owns the captured geometry and
// writer exclusion; Runtime remains the only owner of document state.
const fail = message => { throw Error(message); };
const finite = n => typeof n === 'number' && Number.isFinite(n) && Math.abs(n) <= 1e7;
const id = s => typeof s === 'string' && /^[0-9a-f]{32}$/.test(s) && !/^0+$/.test(s);
const rect = a => Array.isArray(a) && a.length === 4 && a.every(finite) && a[2] > 0 && a[3] > 0 && finite(a[0]+a[2]) && finite(a[1]+a[3]);
const near = (a,b) => Math.abs(a-b) <= 1e-7;
const targetFields=['runtimeEpoch','viewId','viewEpoch','attachmentEpoch'];
const sameBasis = (a,b,withGeneration=true) => !!a && !!b && typeof a.owner==='string' && a.owner.length>0 && id(a.documentId) && a.target && b.target && a.owner===b.owner && a.documentId===b.documentId && (!withGeneration || a.generation===b.generation) && targetFields.every(k=>typeof a.target[k]==='string' && a.target[k]===b.target[k]);

function input(frame, children) {
  if (!rect(frame) || !Array.isArray(children) || children.length > 4096) fail('INVALID_LAYOUT');
  const seen = new Set();
  for (const c of children) {
    if (!c || !id(c.id) || seen.has(c.id) || !rect(c.rect)) fail('INVALID_LAYOUT');
    seen.add(c.id);
  }
}
function output(children, targets) {
  return children.map((child,i) => {
    const dx=targets[i][0]-child.rect[0], dy=targets[i][1]-child.rect[1];
    if (!finite(dx) || !finite(dy)) fail('INVALID_LAYOUT');
    return {id:child.id, before:[...child.rect], after:[targets[i][0],targets[i][1],child.rect[2],child.rect[3]], matrix:[1,0,0,1,near(dx,0)?0:dx,near(dy,0)?0:dy]};
  });
}

// Rectangles are [x,y,width,height], in world units, and children are ordered
// explicitly by the caller. No hierarchy or geometry is inferred here.
export function planFlow({frame,children,direction='horizontal',padding=[0,0,0,0],gap=0,align='start',distribution='packed'}) {
  input(frame,children);
  if (!['horizontal','vertical'].includes(direction) || !Array.isArray(padding) || padding.length!==4 || !padding.every(n=>finite(n)&&n>=0) || !finite(gap) || gap<0 || !['start','center','end'].includes(align) || !['packed','space-between'].includes(distribution)) fail('INVALID_LAYOUT');
  const horizontal=direction==='horizontal', [top,right,bottom,left]=padding;
  const mainOrigin=horizontal?frame[0]+left:frame[1]+top, crossOrigin=horizontal?frame[1]+top:frame[0]+left;
  const mainSize=horizontal?frame[2]-left-right:frame[3]-top-bottom, crossSize=horizontal?frame[3]-top-bottom:frame[2]-left-right;
  const mainIndex=horizontal?2:3, crossIndex=horizontal?3:2;
  const sum=children.reduce((v,c)=>v+c.rect[mainIndex],0);
  if (mainSize<0 || crossSize<0 || sum+gap*Math.max(0,children.length-1)>mainSize+1e-7 || children.some(c=>c.rect[crossIndex]>crossSize+1e-7)) fail('LAYOUT_OVERFLOW');
  const spacing=distribution==='space-between' && children.length>1 ? (mainSize-sum)/(children.length-1) : gap;
  let cursor=mainOrigin;
  const targets=children.map(c=>{
    const remainder=crossSize-c.rect[crossIndex];
    const cross=crossOrigin+(align==='center'?remainder/2:align==='end'?remainder:0);
    const pos=horizontal?[cursor,cross]:[cross,cursor];cursor+=c.rect[mainIndex]+spacing;return pos;
  });
  return output(children,targets);
}

// Pin the old child rectangle to the corresponding start, center or end of
// the resized frame. Child size is fixed; constraints are not persisted.
export function planConstraints({beforeFrame,afterFrame,children,horizontal='start',vertical='start'}) {
  input(beforeFrame,children);
  if (!rect(afterFrame) || !['start','center','end'].includes(horizontal) || !['start','center','end'].includes(vertical)) fail('INVALID_LAYOUT');
  const shift=(axis,mode)=>afterFrame[axis]-beforeFrame[axis]+(afterFrame[axis+2]-beforeFrame[axis+2])*(mode==='end'?1:mode==='center'?0.5:0);
  return output(children,children.map(c=>{
    const h=c.horizontal??horizontal,v=c.vertical??vertical;
    if (!['start','center','end'].includes(h) || !['start','center','end'].includes(v)) fail('INVALID_LAYOUT');
    return [c.rect[0]+shift(0,h),c.rect[1]+shift(1,v)];
  }));
}

// Requires exclusive access for the entire operation. Never replay a failed
// prefix: inspect a fresh Runtime basis after any error or uncertain outcome.
export async function applyPlan(controller,{sectionId,basis,plan}) {
  if (!id(sectionId) || !sameBasis(basis,basis) || typeof basis.generation!=='string' || !Array.isArray(plan) || !controller || typeof controller.readSection!=='function' || typeof controller.queryObjects!=='function' || typeof controller.readSceneBasis!=='function' || typeof controller.transformObjects!=='function') fail('INVALID_LAYOUT');
  basis=structuredClone(basis);plan=structuredClone(plan);
  input([0,0,1,1],plan.map(p=>({id:p.id,rect:p.before})));
  for (const p of plan) {
    if (!rect(p.after) || !Array.isArray(p.matrix) || p.matrix.length!==6 || p.matrix.slice(0,4).some((v,i)=>v!==[1,0,0,1][i]) || !p.matrix.slice(4).every(finite) || !near(p.before[0]+p.matrix[4],p.after[0]) || !near(p.before[1]+p.matrix[5],p.after[1]) || p.before[2]!==p.after[2] || p.before[3]!==p.after[3]) fail('INVALID_LAYOUT');
  }
  const currentBasis=await controller.readSceneBasis(), section=await controller.readSection(sectionId), query=await controller.queryObjects();
  if (!sameBasis(basis,currentBasis) || section.generation!==basis.generation || query.generation!==basis.generation) fail('STALE');
  const ids=plan.map(p=>p.id), actual=section.children;
  if (!section.available || section.objectId!==sectionId || ids.includes(sectionId) || !Array.isArray(actual) || actual.length!==ids.length || new Set(actual).size!==actual.length || actual.some(x=>!ids.includes(x))) fail('HIERARCHY_MISMATCH');
  for (const p of plan) {
    const o=query.objects.find(o=>o.objectId===p.id), b=o?.bounds;
    if (!Array.isArray(b) || b.length!==4 || ![b[0],b[1],b[2]-b[0],b[3]-b[1]].every((v,i)=>near(v,p.before[i]))) fail('GEOMETRY_MISMATCH');
  }
  let current=basis.generation;const receipts=[];
  for (const p of plan) {
    if (!p.matrix[4] && !p.matrix[5]) continue;
    try {
      const result=await controller.transformObjects({objectIds:[p.id],matrix:p.matrix,generation:current});
      if (result?.changed!==true) fail('TRANSFORM_NOT_APPLIED');
      receipts.push({id:p.id,result});
      const next=await controller.readSceneBasis();
      if (!sameBasis(basis,next,false)) fail('STALE');
      current=next.generation;
    } catch (cause) {
      const error=Error('LAYOUT_APPLY_INCOMPLETE',{cause});error.receipts=receipts;error.failedId=p.id;throw error;
    }
  }
  return {generation:current,receipts};
}
