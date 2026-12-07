import fs from 'node:fs/promises';
import path from 'node:path';

export async function stageWebConsumer(source, destination) {
  const files = [
    'axiom.mjs', 'axiom.d.mts', 'internal', 'api', 'axiom.wasm', 'axiom.data',
    'pointer_input.mjs', 'text_input.mjs', 'package.json', 'README.md', 'example.html',
    'demo-boards.mjs', 'demo-diagnostics.mjs', 'demo-icon.svg', 'diagnostics', 'serve.py', 'licenses',
  ];
  await fs.mkdir(destination);
  for (const file of files) {
    await fs.cp(path.resolve(source, file), path.join(destination, file), {recursive: true});
  }
}
