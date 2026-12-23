// Isolated local fixtures only. The caller supplies already-provisioned test
// certificates; this file never installs certificates or changes system trust.
import {createServer as createHttpsServer} from 'node:https';
import {createServer as createTcpServer} from 'node:net';
import {readFile} from 'node:fs/promises';
import {createRequire} from 'node:module';
import {fileURLToPath} from 'node:url';
import {resolve} from 'node:path';

export async function startFixtures({key,cert,ca,alternate,WebSocketServer}) {
  const servers=[], sockets=new Set(), wss=[];
  const listen = server => new Promise((resolve,reject)=>{
    servers.push(server);server.on('connection',socket=>{sockets.add(socket);socket.on('close',()=>sockets.delete(socket));});
    server.once('error',reject);server.listen(0,'127.0.0.1',()=>{server.off('error',reject);resolve(server.address().port);});
  });
  const wsServer = async (credentials,behavior) => {
    const server=createHttpsServer({...credentials,ca,requestCert:true,rejectUnauthorized:true},(_req,res)=>{res.writeHead(404);res.end();});
    const socketServer=new WebSocketServer({noServer:true,maxPayload:12*1024*1024,perMessageDeflate:false});wss.push(socketServer);
    server.on('upgrade',(req,socket,head)=>{
      if(!socket.authorized || req.url!=='/axiom'){socket.destroy();return;}
      socketServer.handleUpgrade(req,socket,head,ws=>{
        ws.on('error',()=>{});
        if(behavior==='echo') ws.on('message',(data,binary)=>{if(binary)ws.terminate();else ws.send(data,{binary:false});});
        else setTimeout(()=>ws.terminate(),1000);
      });
    });
    return listen(server);
  };
  try {
    const echo=await wsServer({key,cert},'echo'), disconnect=await wsServer({key,cert},'disconnect');
    const redirectServer=createHttpsServer({key,cert,ca,requestCert:true,rejectUnauthorized:true});
    redirectServer.on('upgrade',(_req,socket)=>socket.end(`HTTP/1.1 302 Found\r\nLocation: wss://127.0.0.1:${echo}/axiom\r\nContent-Length: 0\r\n\r\n`));
    const redirect=await listen(redirectServer);
    const handshake=await listen(createTcpServer(socket=>socket.end('not TLS')));
    const cancel=await listen(createTcpServer(()=>{}));
    const wrongPeer=alternate ? await wsServer(alternate,'echo') : undefined;
    const close=async()=>{for(const socket of sockets)socket.destroy();for(const item of wss)item.close();
      await Promise.all(servers.map(server=>new Promise(done=>server.close(()=>done()))));};
    return {ports:{echo,disconnect,redirect,handshake,cancel,...(wrongPeer?{wrongPeer}:{})},close};
  } catch(error) {for(const socket of sockets)socket.destroy();for(const item of wss)item.close();for(const server of servers)server.close();throw error;}
}

if (process.argv[1] && resolve(process.argv[1]) === fileURLToPath(import.meta.url)) {
  const {AXIOM_TEST_CERT,AXIOM_TEST_KEY,AXIOM_TEST_CA,AXIOM_TEST_ALT_CERT,AXIOM_TEST_ALT_KEY,AXIOM_TEST_MODULES}=process.env;
  if (!AXIOM_TEST_CERT || !AXIOM_TEST_KEY || !AXIOM_TEST_CA || !AXIOM_TEST_MODULES || Boolean(AXIOM_TEST_ALT_CERT)!==Boolean(AXIOM_TEST_ALT_KEY))
    throw new Error('Provide test cert, key, CA, ws module directory, and optional alternate cert/key.');
  const {WebSocketServer}=createRequire(resolve(AXIOM_TEST_MODULES,'package.json'))('ws');
  const alternate=AXIOM_TEST_ALT_CERT?{cert:await readFile(AXIOM_TEST_ALT_CERT),key:await readFile(AXIOM_TEST_ALT_KEY)}:undefined;
  const fixture=await startFixtures({cert:await readFile(AXIOM_TEST_CERT),key:await readFile(AXIOM_TEST_KEY),
    ca:await readFile(AXIOM_TEST_CA),alternate,WebSocketServer});
  process.stdout.write(JSON.stringify(fixture.ports)+'\n');
  const stop=async()=>{await fixture.close();process.exit(0);};
  process.once('SIGINT',stop);process.once('SIGTERM',stop);
}
