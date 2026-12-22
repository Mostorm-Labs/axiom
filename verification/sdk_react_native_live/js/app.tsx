import React, {useEffect, useState} from 'react';
import {AppRegistry, Text, View} from 'react-native';
import {AxiomCanvasView, createNativeController, type Controller,
  type NativeController, type RuntimeState} from '@mostorm/axiom-react-native';

const options = (id: string) => ({documentId: id, permission: 'localSingleUser' as const});
const doc = 'aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa', retry = 'bbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbb';
const wait = (ms: number) => new Promise<void>(resolve => setTimeout(resolve, ms));
const check = (value: unknown, message: string) => {if (!value) throw new Error(message);};
const encode = (value: string) => new Uint8Array(Array.from(value, char => char.charCodeAt(0)));
const row = (i: number) => ({status: 1, data: {id: `shape-${i}`, name: 'displayGraphics',
  x: i * 12, y: 0, width: 10, height: 10, item: {id: 0},
  bgColor: '{"placeIndex":11}', lineColor: '{"placeIndex":0}'}});
const page = (rows: ReturnType<typeof row>[]) => encode(JSON.stringify({version: 1, rows}));
let started = false;

function App() {
  const [controller, setController] = useState<NativeController | null>(null);
  const [label, setLabel] = useState('Starting');
  const attach = async (c: NativeController) => {
    setController(c);
    for (let attempt = 0; attempt < 100; attempt++) {
      await wait(50);
      try {if ((await c.readState()).surface.available) return;} catch (_) {}
    }
    throw new Error('canvas attachment timeout');
  };
  const detach = async (c: NativeController) => {setController(null); await wait(100); await c.close();};
  useEffect(() => {
    if (started) return;
    started = true;
    (async () => {
      let c = await createNativeController(options(doc));
      const common: Controller = c; // Existing Controller assignability is preserved.
      await attach(c);
      const phases: string[] = [];
      const report = await c.importLegacyJson(page([row(1)]), {onProgress: p => phases.push(p.phase)});
      check(report.converted === 1, 'once');
      const pendingState: Promise<RuntimeState> = common.readState();
      check(typeof pendingState.then === 'function', 'readState must return a Promise');
      let state = await pendingState;
      check(state.objects === 1, 'initial objects');
      const frontier = [8, 1, 16, 1, 24, 1];
      const snap = await c.captureSnapshot({generation: state.generation, documentRevision: '1', recoveryFrontier: frontier});
      check(snap.bytes.length > 0, 'snapshot bytes');
      const meta = {documentRevision: '1', recoveryFrontier: frontier, checkpointDigest: snap.checkpointDigest, resourceBinding: '1'};
      await detach(c);
      c = await createNativeController({...options(doc), restore: {bytes: snap.bytes, metadata: meta}});
      await attach(c);
      const reopenedPromise: Promise<RuntimeState> = c.readState();
      check(typeof reopenedPromise.then === 'function', 'restored readState must return a Promise');
      state = await reopenedPromise;
      check(state.objects === 1, 'reload objects');
      await detach(c);
      c = await createNativeController(options(retry));
      await attach(c);
      const first = await c.beginLegacyImport();
      await first.cancel();
      await detach(c);
      c = await createNativeController(options(retry));
      await attach(c);
      const importer = await c.beginLegacyImport();
      await importer.append(page([row(2)]));
      await importer.append(page([row(3)]));
      const current = await importer.progress();
      const result = await importer.finish();
      check(result.converted === 2, 'stream');
      check((await c.readState()).objects === 2, 'retry objects');
      check(phases.length > 0 && current.phase, 'progress');
      await detach(c);
      setLabel('PASS JS bridge: once reload cancel retry stream progress');
      console.log('AXIOM_RN_JS_PASS once=1 reload=1 cancelRetry=1 append=2 progress=1');
    })().catch((error: unknown) => {
      const message = error instanceof Error ? error.stack || error.message : String(error);
      setLabel('FAIL ' + message);
      console.error('AXIOM_RN_JS_FAIL', message);
    });
  }, []);
  return <View style={{flex: 1}}><Text>{label}</Text>{controller &&
    <AxiomCanvasView key={controller.sessionToken} style={{flex: 1}} sessionToken={controller.sessionToken}/>}</View>;
}
AppRegistry.registerComponent('RNProbe', () => App);
