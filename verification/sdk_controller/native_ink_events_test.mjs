// node --experimental-strip-types --test verification/sdk_controller/native_ink_events_test.mjs
// Only substitute the RN platform and TurboModule. Use the public controller factory and dispatcher.
import {register} from 'node:module';
import {test} from 'node:test';
import assert from 'node:assert/strict';

register('data:text/javascript,' + encodeURIComponent(`
  export function resolve(id, context, next) {
    const source = id === 'react-native' ? 'export const Platform=globalThis.host.platform' :
      id === './specs/NativeAxiom' ? 'export default globalThis.host.module' : null;
    return source ? {url:'data:text/javascript,'+encodeURIComponent(source),shortCircuit:true} : next(id,context);
  }
`));
const platform = {OS:'windows'};
let calls = 0, reply, startup;
globalThis.host = {platform, module: {
  createSession:async json=> {startup=JSON.parse(json); return '1'.repeat(32);}, close:async()=>{},
  async request(token, json) {
    ++calls;
    assert.equal(token,'1'.repeat(32));
    const request = JSON.parse(json);
    assert.equal(request.command, platform.OS + 'InkPreview');
    if (request.action === 'configure') Object.assign(reply.value.settings, request.settings);
    return JSON.stringify(await reply);
  },
}};
const {createNativeController} = await import('../../sdk/react-native/src/controller.ts');

for (const os of ['windows', 'android']) test(os+' preview is session scoped, deduplicated and optional', async t => {
  platform.OS = os;
  const errors = [], events = [], other = [];
  const controller = await createNativeController({onError: e=>errors.push(e.code)});
  t.after(()=>controller.close());
  const preview = controller[os+'InkPreview'];
  assert.equal(typeof preview.subscribe,'function');
  assert.throws(()=>preview.subscribe(null),{code:'INVALID_ARGUMENT'});
  const dispatch = ()=>controller.dispatchEvents();
  const before = calls;
  await dispatch();
  assert.equal(calls, before);
  const stop = preview.subscribe(value=>events.push(value));
  const second = preview.subscribe(value=>other.push(value));
  reply={ok:false,code:'NOT_ATTACHED'};
  await dispatch();
  assert.equal(calls,before+1);
  assert.equal(events[0].status,'detached');
  const settings={enabled:true,brushMode:'round',opacity:'brush',color:'brush',showDelayMs:0,hideDelayMs:0,hideAfter:'presented'};
  reply={ok:true,value:{status:'ready',settings,reason:null,recoveryCount:0}};
  await dispatch(); await dispatch();
  assert.equal(events.length,2);
  assert.deepEqual(events, other);
  assert.ok(Object.isFrozen(events[1].settings));
  second(); second();
  await preview.configure({color:'#227799'});
  await dispatch();
  assert.equal(events.at(-1).settings.color,'#227799');
  assert.equal(events[1].settings.color,'brush');
  assert.equal(other.length,2);
  const reason = os === 'windows' ? 'presenterUnavailable' : 'driverUnavailable';
  reply.value = {...reply.value,status:'unavailable',reason};
  await dispatch();
  assert.equal(events.at(-1).reason,reason);
  reply.value = {...reply.value,status:'ready',reason:null,recoveryCount:1};
  await dispatch();
  reply.value.recoveryCount=2;
  await dispatch();
  assert.deepEqual(events.slice(-2).map(e=>e.recoveryCount),[1,2]);
  const fail=preview.subscribe(()=>{throw Error('test error');});
  await dispatch();
  assert.deepEqual(errors,['EVENT_LISTENER_FAILED']);
  fail(); stop();
  const end=calls;
  await dispatch();
  assert.equal(calls,end);
  let release;
  const pending=new Promise(resolve=>{release=resolve;});
  const saved=reply;
  reply=pending;
  const cancel=preview.subscribe(()=>events.push('late'));
  const inFlight=dispatch();
  await Promise.resolve();
  cancel();
  release(saved);
  await inFlight;
  assert.notEqual(events.at(-1),'late');
  await controller.close();
  assert.throws(()=>preview.subscribe(()=>{}),{code:'CLOSED'});
});

for (const os of ['windows','android']) test(os+' native ink accepts only whole 0–1000 ms delays', async t=>{
  platform.OS=os;
  const key=os+'InkPreview';
  const settings={showDelayMs:1000, hideDelayMs:1000, hideAfter:'presented', roundSkiaPreview:true};
  const controller=await createNativeController({[key]:settings});
  t.after(()=>controller.close());
  assert.deepEqual(startup[key],settings);
  reply={ok:true,value:{status:'ready',settings:{...settings}}};
  const preview=controller[key];
  for (const field of ['showDelayMs','hideDelayMs']) {
    for (const ms of [0,251,623,1000]) {
      assert.deepEqual((await preview.configure({[field]:ms})).settings,{...settings,[field]:ms});
    }
    const before=calls;
    for (const ms of [-1,0.5,1001,'1000',null]) {
      await assert.rejects(preview.configure({[field]:ms}),{code:'INVALID_ARGUMENT'});
      await assert.rejects(createNativeController({[key]:{[field]:ms}}),{code:'INVALID_ARGUMENT'});
    }
    assert.equal(calls,before);
    assert.deepEqual((await preview.read()).settings,settings);
  }
});

for (const os of ['windows','android']) test(os+' round preview is independent of acceleration', async t=>{
  platform.OS=os;
  const key=os+'InkPreview';
  const settings={roundSkiaPreview:false, hideAfter:'presented', hideDelayMs:250};
  const controller=await createNativeController({[key]:settings});
  t.after(()=>controller.close());
  assert.deepEqual(startup[key],settings);
  reply={ok:true,value:{status:'ready',settings:{...settings}}};
  const preview=controller[key];
  assert.equal((await preview.configure({roundSkiaPreview:true})).settings.roundSkiaPreview,true);
  await assert.rejects(preview.configure({roundSkiaPreview:0}),{code:'INVALID_ARGUMENT'});
  assert.equal((await preview.configure({enabled:false})).settings.roundSkiaPreview,true);
  await assert.rejects(createNativeController({[key]:{roundSkiaPreview:null}}),{code:'INVALID_ARGUMENT'});
});

test('round composition is a Windows-only choice, independent of Skia and handoff', async t=>{
  platform.OS='windows';
  const settings={roundComposition:'inkPresenter',roundSkiaPreview:false,hideDelayMs:250};
  const controller=await createNativeController({windowsInkPreview:settings});
  t.after(()=>controller.close());
  assert.deepEqual(startup.windowsInkPreview,settings);
  reply={ok:true,value:{status:'ready',settings:{...settings}}};
  const preview=controller.windowsInkPreview;
  assert.deepEqual((await preview.read()).settings,settings);
  assert.deepEqual((await preview.configure({roundComposition:'direct2d'})).settings,
    {...settings,roundComposition:'direct2d'});
  await assert.rejects(preview.configure({roundComposition:'auto'}),{code:'INVALID_ARGUMENT'});
  await assert.rejects(createNativeController({windowsInkPreview:{roundComposition:null}}),{code:'INVALID_ARGUMENT'});
  platform.OS='android';
  await assert.rejects(createNativeController({androidInkPreview:settings}),{code:'INVALID_ARGUMENT'});
});

test('read failure, successful retry and async listener isolation', async t=>{
  platform.OS='windows';
  const errors=[], events=[];
  const c=await createNativeController({onError:e=>errors.push(e.code)});
  t.after(()=>c.close());
  const p=c.windowsInkPreview;
  const bad=p.subscribe(async()=>{});
  const off=p.subscribe(event=>events.push(event));
  reply={ok:false,code:'SURFACE_REJECTED'};
  await c.dispatchEvents();
  assert.deepEqual(errors,['ASYNC_LISTENER']);
  assert.deepEqual(events,[{status:'unavailable',reason:'requestFailed',recoveryCount:0}]);
  bad();
  reply={ok:true,value:{status:'ready',settings:{enabled:true}}};
  await c.dispatchEvents();
  assert.equal(events[1].status,'ready');
  assert.equal(events[1].recoveryCount,0);
  assert.equal(events[1].reason,null);
  off();
});

test('closing cancels an in-flight preview read, including its deferred listener', async()=>{
  platform.OS='android';
  const c=await createNativeController({});
  let release;
  reply=new Promise(resolve=>{release=resolve;});
  let delivered=false;
  c.androidInkPreview.subscribe(()=>{delivered=true;});
  const inFlight=c.dispatchEvents();
  await Promise.resolve();
  const close=c.close();
  await Promise.resolve();
  release({ok:true,value:{status:'ready',settings:{enabled:true}}});
  await Promise.all([inFlight,close]);
  assert.equal(delivered,false);
});

test('controller timer works without any state observer or open panel', {timeout:2000}, async t=>{
  platform.OS='windows';
  reply={ok:false,code:'UNSUPPORTED'};
  const controller=await createNativeController({});
  t.after(()=>controller.close());
  const first=await new Promise(resolve=>controller.windowsInkPreview.subscribe(resolve));
  assert.equal(first.status,'unsupported');
  assert.equal(first.reason,'hostUnsupported');
});

test('ink badge distinguishes host readiness, unavailable preview and ineligible tools', async()=>{
  const {inkPreviewBadge}=await import('../../demos/react-native/src/ink-preview-badge.ts');
  const pen=(status,brush='round',patch={},alpha=1)=>inkPreviewBadge({
    status,settings:{enabled:true,brushMode:'round',opacity:'brush',...patch}
  },brush,alpha);
  assert.equal(pen('ready'),'ready');
  assert.equal(pen('unavailable'),'fallback');
  for(const s of ['unsupported','disabled','detached','starting'])assert.equal(pen(s),undefined);
  for(const id of ['marker','laser','fountain'])assert.equal(pen('ready',id),undefined);
  assert.equal(pen('ready','marker',{brushMode:'allInk'}),'ready');
  assert.equal(pen('ready','laser',{brushMode:'allInk'}),undefined);
  assert.equal(pen('ready','round',{},0),undefined);
  assert.equal(pen('ready','round',{opacity:0}),undefined);
  assert.equal(pen('ready','round',{opacity:.4},0),'ready');
});
