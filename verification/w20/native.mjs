import {mkdtemp, readFile, writeFile} from 'node:fs/promises';
import {join} from 'node:path';
import {tmpdir} from 'node:os';
import {createHeadlessController} from '../../sdk/native/node/controller.mjs';
import {verify} from './scenario.mjs';

const [library, revision] = process.argv.slice(2);
const inputs = JSON.parse(await readFile(new URL('./w20-cases.json', import.meta.url)));
const directory = await mkdtemp(join(tmpdir(), 'w20-'));
const open = (documentId, saved) => createHeadlessController({
  library, options:{documentId,permission:'localSingleUser',restore:saved?.metadata},snapshot:saved?.bytes
});
async function save(documentId, saved) {
  const file = join(directory, documentId);
  await writeFile(file, saved.bytes, {flag:'wx', flush:true});
  return {...saved,bytes:new Uint8Array(await readFile(file))};
}
console.log(JSON.stringify(await verify(inputs,revision,open,save)));
