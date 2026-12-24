// Run after prepare.py windows. Inspect the package Metro actually resolves.
const assert = require('node:assert/strict');
const fs = require('node:fs');
const path = require('node:path');
const babel = require('@babel/core');
const plugin = require('./windows-english.cjs');
const directory = path.join(__dirname,'node_modules/@mostorm/axiom-react-native');
const han = /[\u3400-\u9fff]/u;
let count = 0;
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
    ++count;
  }
  babel.traverse(ast, {StringLiteral:check,JSXText:check,TemplateElement({node}) {
    assert.doesNotMatch(node.value.cooked,han, file+' line '+node.loc.start.line+' has untranslated text');
  }});
}
assert.ok(count>100);
const fixture = "const appLabel='无名称'; const heading=board.name || appLabel; const echo = (input) => input;";
const transformed = filename => babel.transformSync(fixture,{babelrc:false,configFile:false,filename,plugins:[plugin]}).code;
assert.match(transformed(path.join(directory,'example.tsx')),/Untitled/);
assert.match(transformed(path.join(__dirname,'unrelated.js')),/无名称/);
assert.doesNotMatch(fs.readFileSync(path.join(__dirname,'AxiomRNPhysical.cpp'),'utf8'),han);
console.log('Checked '+count+' literals and the Windows host.');
