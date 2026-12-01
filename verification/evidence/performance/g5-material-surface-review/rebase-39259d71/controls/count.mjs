import assert from 'node:assert/strict';
import {createHash} from 'node:crypto';
import {writeFile} from 'node:fs/promises';
import {pathToFileURL} from 'node:url';

const [url, output, expectedRevision] = process.argv.slice(2);
if (!url || !output || !expectedRevision) {
  throw Error('Usage: node count.mjs <example.html URL> <result.json> <expected SDK revision>');
}
const playwright = process.env.PLAYWRIGHT_MODULE
  ? pathToFileURL(process.env.PLAYWRIGHT_MODULE)
  : new URL('../../../../../node_modules/playwright/index.mjs', import.meta.url);
const {chromium} = await import(playwright.href);
const browser = await chromium.launch({
  executablePath: process.env.CHROME_EXECUTABLE || undefined,
  headless: true, args: ['--no-proxy-server'],
});
const panSteps = 6;
const cases = [];

try {
  const page = await browser.newPage({ignoreHTTPSErrors:true, viewport:{width:1000,height:700}});
  const errors = [];
  page.on('pageerror', error => errors.push(error.message));
  await page.addInitScript(() => {
    window.panelProbe = {active:false, panels:[], inside:null, frameCalls:0, listenerStateReads:0};
    const stringify = JSON.stringify, parse = JSON.parse;
    JSON.stringify = (value, ...args) => {
      const p = window.panelProbe;
      if (p.active && typeof value?.command === 'string') {
        if (value.command === 'frame') ++p.frameCalls;
        // Match the named SDK listener dispatcher in the unminified facade.
        if (value.command === 'state' && !p.inside && /\bat dispatch\s*\(/.test(new Error().stack)) {
          ++p.listenerStateReads;
        }
        if (p.inside) p.inside.commands.push([value.command,value.action].filter(Boolean).join('/'));
      }
      return stringify.call(JSON,value,...args);
    };
    JSON.parse = (s, ...args) => {
      const value = parse.call(JSON,s,...args), record = window.panelProbe.inside;
      const cells = value?.value?.cells;
      if (record && Array.isArray(cells) && record.commands.at(-1) === 'table/read') {
        record.tableCells += cells.length;
        record.tableResponseBytes += new TextEncoder().encode(s).length;
        // Count exactly the callbacks invoked by .some(), including short circuiting.
        Object.defineProperty(cells, 'some', {value(callback, thisArg) {
          const traversal = {visited:0};
          record.tableSome.push(traversal);
          return Array.prototype.some.call(this,(...args) => {
            ++traversal.visited;
            return callback.apply(thisArg,args);
          });
        }});
      }
      return value;
    };
  });
  let demoSHA;
  await page.route('**/example.html', async route => {
    const response = await route.fetch(), original = await response.text();
    const sync = 'syncContext(state); syncBackground();';
    assert(original.includes(sync));
    assert(original.includes('sdk = await createRuntime'));
    demoSHA = createHash('sha256').update(original).digest('hex');
    const body = original.replace('sdk = await createRuntime','sdk = window.probeRuntime = await createRuntime')
      .replace(sync,`
        const probe = window.panelProbe;
        if (!probe.active) { ${sync} }
        else {
          const row = {generation:state.generation, selectionRevision:state.selectionRevision,
            camera:state.camera, commands:[], tableCells:0, tableResponseBytes:0, tableSome:[]};
          probe.inside = row;
          try { ${sync} } finally { probe.inside = null; probe.panels.push(row); }
        }`);
    await route.fulfill({response,body});
  });
  for (const dimension of [0,2,32]) {
    await page.goto(url);
    await page.locator('#tools[aria-busy="false"]').waitFor();
    const observation = await page.evaluate(async ({dimension,panSteps}) => {
      const sdk = window.probeRuntime, probe = window.panelProbe;
      const paint = () => new Promise(resolve => requestAnimationFrame(() => requestAnimationFrame(resolve)));
      await sdk.selectTool('select');
      if (dimension) {
        await sdk.table.create({rows:dimension,columns:dimension,x:300,y:180});
        await sdk.text.finish();
      }
      await paint(); await paint();
      const state = () => {
        const {camera, generation, selectionRevision, selected, objects} = sdk.readState();
        return {camera,generation,selectionRevision,selected,objects};
      };
      const before = state(), build = sdk.readBuildInfo();
      probe.active = true;
      for (let i=0; i<panSteps; ++i) { await sdk.panBy(3,1); await paint(); }
      probe.active = false;
      const {panels,frameCalls,listenerStateReads} = probe;
      return {dimension,build,before,after:state(),frameCalls,listenerStateReads,panels};
    },{dimension,panSteps});
    assert.equal(observation.build.sourceRevision,expectedRevision);
    assert.equal(observation.build.dirty,false);
    assert.equal(observation.before.objects,dimension ? 1 : 0);
    assert.equal(observation.before.selected.length,dimension ? 1 : 0);
    assert.deepEqual(observation.after.selected,observation.before.selected);
    assert.equal(observation.after.generation,observation.before.generation);
    assert.equal(observation.after.selectionRevision,observation.before.selectionRevision);
    assert.equal(observation.after.camera.x,observation.before.camera.x-3*panSteps);
    assert.equal(observation.after.camera.y,observation.before.camera.y-panSteps);
    assert.equal(new Set(observation.panels.map(x=>x.camera.x)).size,panSteps);
    cases.push(observation);
  }
  assert.deepEqual(errors,[]);
  const result = {workload:'six public-API camera pans, main thread call counts only',
    browser:browser.version(),viewport:[1000,700],panSteps,demoSHA256:demoSHA,cases};
  await writeFile(output,JSON.stringify(result,null,2)+'\n');
} finally {
  await browser.close();
}
