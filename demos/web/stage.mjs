import {execFile} from 'node:child_process';
import {cp, readFile} from 'node:fs/promises';
import path from 'node:path';
import {fileURLToPath} from 'node:url';
import {promisify} from 'node:util';

const stage = fileURLToPath(new URL('../../tools/release/demo_package.py', import.meta.url));

export async function stageWebConsumer(source, destination) {
  const manifest = await readFile(path.join(source, 'manifest.json'), 'utf8').catch(error => {
    if (error.code !== 'ENOENT') throw error;
  });
  if (manifest && JSON.parse(manifest).kind === 'web-demo') {
    // Test the extracted Demo as shipped. Never repair a missing asset from the checkout.
    await cp(source, destination, {recursive: true});
    return;
  }
  const python = process.env.AXIOM_DEMO_PYTHON || (process.platform === 'win32' ? 'python' : 'python3');
  await promisify(execFile)(python, [stage, '--web-sdk', source, '--output', destination]);
}
