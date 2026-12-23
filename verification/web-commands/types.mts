import {createWebCommandClient, type WebCommandTarget, type WebController} from '../../sdk/web/axiom.mjs';
declare const controller: WebController;
const api=createWebCommandClient();
const target:WebCommandTarget={sessionId:'s',canvasId:'c',connectionId:'i'};
api.register({target,controller,authorize: permission=>permission==='read'});
const read=await api.execute({command:'live_read',target});
await api.batch({target,basis:read.basis,changes:[]});
await api.execute({command:'live_screenshot',target});
// @ts-expect-error a draft revision is not a Live basis
await api.batch({target,basis:'draft-revision',changes:[]});
// @ts-expect-error every call explicitly selects its target
await api.execute({command:'live_read'});
// @ts-expect-error changes are typed Scene patches
await api.batch({target,basis:read.basis,changes:[{action:'add'}]});
