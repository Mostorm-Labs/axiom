// A real MCP client, scoped to the exact target supplied by its operator.
import {Client} from '@modelcontextprotocol/sdk/client/index.js';
import {StreamableHTTPClientTransport} from '@modelcontextprotocol/sdk/client/streamableHttp.js';
const required=(name:string) => {const value=process.env[name];if(!value)throw Error(`Missing ${name}`);return value;};
const url=new URL(required('AXIOM_GATEWAY_MCP_URL'));
if (!(url.protocol==='https:' || url.protocol==='http:' && ['localhost','127.0.0.1'].includes(url.hostname)) || url.username || url.password || url.search || url.hash) throw Error('Invalid gateway URL');
const sessionId=required('AXIOM_GATEWAY_SESSION_ID'),canvasId=required('AXIOM_GATEWAY_CANVAS_ID');
const transport=new StreamableHTTPClientTransport(url,{requestInit:{headers:{Authorization:`Bearer ${required('AXIOM_GATEWAY_CLIENT_TOKEN')}`}}});
const client=new Client({name:'axiom-gateway-example',version:'1'});
try {
  await client.connect(transport);
  const listed=await client.callTool({name:'live_targets',arguments:{}});
  if (listed.isError || !Array.isArray(listed.content) || listed.content[0]?.type!=='text') throw Error('Discovery failed');
  const targets=JSON.parse(listed.content[0].text),target=targets.find((x:any)=>x.sessionId===sessionId && x.canvasId===canvasId);
  if (!target) throw Error('Authorized board is not connected');
  const selected=await client.callTool({name:'live_select',arguments:{target}});if(selected.isError)throw Error('Selection failed');
  const read=await client.callTool({name:'live_read',arguments:{target}});if(read.isError)throw Error('Read failed');
  console.log(JSON.stringify(read,null,2));
} finally {try {await transport.terminateSession();} finally {await client.close();}}
