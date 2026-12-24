// Local, opt-in reference host. Supply distinct secrets through the process environment.
import {startLoopbackGateway} from './gateway.js';
const required=(name:string) => {const value=process.env[name];if(!value)throw Error(`Missing ${name}`);return value;};
const origin=required('AXIOM_GATEWAY_ORIGIN');
const sessionId=required('AXIOM_GATEWAY_SESSION_ID'),canvasId=required('AXIOM_GATEWAY_CANVAS_ID');
const browserToken=required('AXIOM_GATEWAY_BROWSER_TOKEN'),clientToken=required('AXIOM_GATEWAY_CLIENT_TOKEN');
const gateway=await startLoopbackGateway({origin,port:0,
  browsers:[{token:browserToken,peerId:'example-device',sessionId,canvasId,permissions:['read','write']}],
  clients:[{token:clientToken,targets:[{sessionId,canvasId,permissions:['read','write']}]}],
});
console.log(`MCP: http://127.0.0.1:${gateway.port}/mcp\nBrowser Agent: ws://127.0.0.1:${gateway.port}/agent`);
let closing=false;
const close=async()=>{if(closing)return;closing=true;await gateway.close();process.exit(0);};
process.once('SIGINT',()=>void close());process.once('SIGTERM',()=>void close());
