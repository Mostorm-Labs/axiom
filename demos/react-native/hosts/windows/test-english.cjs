// Run after prepare.py windows. Inspect the package Metro actually resolves.
const assert = require('node:assert/strict');
const fs = require('node:fs');
const path = require('node:path');
const babel = require('@babel/core');
const plugin = require('./windows-english.cjs');
const directory = path.join(__dirname,'node_modules/@mostorm/axiom-react-native');
const han = /[\u3400-\u9fff]/u;
let count = 0;
const visible = new Set();
for (const file of fs.readdirSync(directory, {recursive:true})) {
  if (!/\.(tsx?|m?js)$/.test(file) || /\.d\.ts$/.test(file)) continue;
  const filename = path.join(directory,file);
  const source = fs.readFileSync(filename, 'utf8');
  if (!han.test(source)) continue;
  const {ast} = babel.transformSync(source, {
    ast:true,code:false,babelrc:false,configFile:false,filename,
    parserOpts:{plugins:['typescript','jsx']}, plugins:[plugin],
  });
  function check({node}) {
    assert.doesNotMatch(node.value,han, file+' line '+node.loc.start.line+' has untranslated text');
    visible.add(node.value);
    ++count;
  }
  babel.traverse(ast, {StringLiteral:check,JSXText:check,TemplateElement({node}) {
    assert.doesNotMatch(node.value.cooked,han, file+' line '+node.loc.start.line+' has untranslated text');
  }});
}
assert.ok(count>100);
for (const label of ['Draw with NearHub AI…','NearHub AI is drawing…','Send','Stop','Untitled',
  'Connect Codex','Grant board access','Revoke board access','Hide all UI','Show only input box']) {
  assert.ok(visible.has(label), 'Missing Windows label '+label);
}
assert.ok(!visible.has('Draw with Codex…'));
const fixture = "const appLabel='无名称'; const heading=board.name || appLabel; const echo = (input) => input;";
const transformed = filename => babel.transformSync(fixture,{babelrc:false,configFile:false,filename,plugins:[plugin]}).code;
assert.match(transformed(path.join(directory,'example.tsx')),/Untitled/);
assert.match(transformed(path.join(__dirname,'unrelated.js')),/无名称/);
assert.doesNotMatch(fs.readFileSync(path.join(__dirname,'AxiomRNPhysical.cpp'),'utf8'),han);
// The Windows host paints the editor chrome even when selection controls
// must stay in the main RNW island. Check the module Metro actually stages.
const adapter = babel.transformFileSync(path.join(directory, 'src/selection-popup.windows.tsx'), {
  babelrc:false, configFile:false,
  plugins:['@babel/plugin-transform-typescript', '@babel/plugin-transform-modules-commonjs'],
}).code;
for (const [host, chrome, portal] of [
  [null, false, false],
  [{getConstants:() => ({version:1})}, true, false],
  [{getConstants:() => ({selectionPortal:false})}, true, false],
  [{getConstants:() => ({selectionPortal:true})}, true, true],
]) {
  const context = {exports:{}, require:name => name === 'react-native'
    ? {TurboModuleRegistry:{get:() => host}} : {}};
  require('node:vm').runInNewContext(adapter, context);
  assert.equal(context.exports.hasNativeChrome, chrome);
  assert.equal(context.exports.hasNativePopup, portal);
}
console.log('Checked '+count+' literals and the Windows host.');
