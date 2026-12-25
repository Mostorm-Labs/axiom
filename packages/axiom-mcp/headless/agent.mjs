// Explicit opt-in Agent for an already authorized exclusive owner.
import WebSocket from 'ws';
import {createLiveAgent} from '../../axiom-live/index.mjs';
import {createWebCommandClient} from '../../../sdk/web/axiom.mjs';

export function createHeadlessGatewayAgent({owner, origin, sessionId, canvasId, onState}) {
  if (!owner || typeof origin !== 'string') throw Error('INVALID_OPTIONS');
  class OriginSocket extends WebSocket {constructor(url) {super(url, {origin});}}
  const agent=createLiveAgent({controller:owner.controller,sessionId,canvasId,WebSocket:OriginSocket,
    commands:createWebCommandClient(),authorize:()=>owner.authorized,onState});
  return Object.freeze({
    start({url,token}) {if(!owner.authorized) throw Error('OWNER_UNAVAILABLE');agent.start({url,token,gateway:true});},
    stop() {owner.revoke();agent.stop();},
    get state() {return agent.state;},get target() {return agent.target;},
  });
}
