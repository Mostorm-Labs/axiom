import type {Runtime,Controller,RectangleTemplate,TemplateInstruction} from '../../sdk/web/axiom.mjs';

export async function run(runtime:Runtime|Controller,template:RectangleTemplate) {
  const basis = await runtime.readSceneBasis();
  const permissionRevision = await runtime.readTemplatePermission({basis});
  const creation = await runtime.instantiateTemplate({basis,permissionRevision,template,theme:[1,0,0,1]});
  const instruction:TemplateInstruction = {op:'setOpacity',target:creation.materializedId,value:0.25};
  await runtime.runTemplateScript({basis:await runtime.readSceneBasis(),permissionRevision,creation,
    budget:1,script:[instruction]});
  const read = await runtime.readTemplateInstance({basis:await runtime.readSceneBasis(),permissionRevision,
    instanceId:creation.instanceId});
  // @ts-expect-error The host cannot authorize arbitrary source edits through this interface.
  const unsupported:TemplateInstruction = {op:'sourceOpacity',target:read.sourceId,value:1};
  // @ts-expect-error A caller-supplied instance ID is insufficient for a write.
  await runtime.runTemplateScript({basis,permissionRevision,instanceId:read.instanceId,budget:1,script:[instruction]});
  return read.opacity;
}
