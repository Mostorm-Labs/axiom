import {test} from 'node:test';
import assert from 'node:assert/strict';
import {createCli,completions} from '../../demos/web-cli/cli.mjs';

test('explicit selection, one-use basis, batch fencing and permission changes', async()=>{
  const target={sessionId:'s',canvasId:'a',connectionId:'c'}, boards=new Map([['A',{target}]]);
  let allowed=true, calls=[], result={status:'applied'}, fail=false;
  const client={capabilities:async()=>({permissions:{read:allowed,write:allowed}}),execute:async request=>{
    calls.push(request); if(!allowed)throw Object.assign(Error(),{code:'LIVE_ACCESS_DENIED'});
    if(request.command==='live_read')return {basis:{token:'opaque'},scene:{version:1,objects:[]}};
    if(fail)throw Object.assign(Error(),{code:'LIVE_WRITE_OUTCOME_UNKNOWN'});return result;
  }};
  const cli=createCli({client,boards});
  await assert.rejects(cli.execute('read'),/SELECT_BOARD_FIRST/);
  await cli.execute('select A');await assert.rejects(cli.execute('patch []'),/READ_REQUIRED/);
  const beforeInvalid=calls.length;await assert.rejects(cli.execute('process.exit()'),/UNKNOWN_COMMAND_OR_ARGUMENTS/);assert.equal(calls.length,beforeInvalid);
  await cli.execute('read');await cli.execute('patch []');await assert.rejects(cli.execute('patch []'),/READ_REQUIRED/);
  await cli.execute('read');fail=true;
  const lost=await cli.batch('patch []\nread\npatch []');assert.equal(lost.error,'LIVE_WRITE_OUTCOME_UNKNOWN');assert.equal(lost.line,1);
  await assert.rejects(cli.execute('patch []'),/READ_REQUIRED/);fail=false;
  await cli.execute('read');result={status:'failed',results:[{status:'applied'}],failed:{outcome:'unknown'},remainingFrom:2};
  const partial=await cli.batch('patch []\nread');assert.equal(partial.status,'stopped');assert.equal(partial.results.length,1);
  await assert.rejects(cli.execute('patch []'),/READ_REQUIRED/);
  allowed=false;await assert.rejects(cli.execute('export scene'),error=>error.code==='LIVE_ACCESS_DENIED');
  assert.deepEqual(completions('rea'),['read']);
  assert.equal(calls.filter(x=>x.command==='live_patch').length,3);
});

test('selection and invalidation discard a previously read basis', async()=>{
  const boards=new Map([['A',{target:{id:'a'}}],['B',{target:{id:'b'}}]]);
  const client={execute:async()=>({basis:{opaque:1},scene:{}})};
  const cli=createCli({client,boards});await cli.execute('select A');await cli.execute('read');await cli.execute('select B');
  await assert.rejects(cli.execute('patch []'),/READ_REQUIRED/);
  await cli.execute('read');cli.invalidate();await assert.rejects(cli.execute('patch []'),/READ_REQUIRED/);
});
