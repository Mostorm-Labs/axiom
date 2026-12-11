import fs from 'node:fs/promises';
import path from 'node:path';

export async function stageWebConsumer(source, destination) {
  const files = [
    'axiom.mjs', 'axiom.d.mts', 'internal', 'api', 'axiom.wasm',
    'pointer_input.mjs', 'text_input.mjs', 'package.json', 'README.md', 'example.html',
    'demo-boards.mjs', 'demo-diagnostics.mjs', 'demo-icon.svg', 'serve.py', 'licenses',
  ];
  await fs.mkdir(destination);
  for (const file of files) {
    await fs.cp(path.resolve(source, file), path.join(destination, file), {recursive: true});
  }
  const fonts = path.join(destination, 'font-assets');
  await fs.mkdir(path.join(fonts, 'fonts', 'Xiaolai'), {recursive: true});
  await fs.copyFile(new URL('../../assets/fonts/noto-sans-cjk-sc/NotoSansCJKsc-Regular.otf', import.meta.url),
    path.join(fonts, 'axiom-font.otf'));
  await fs.copyFile(new URL('../../assets/fonts/noto-sans-cjk-sc/resource.json', import.meta.url),
    path.join(fonts, 'noto-font.json'));
  await fs.copyFile(new URL('../../assets/fonts/imported/catalog.json', import.meta.url),
    path.join(fonts, 'fonts', 'catalog.json'));
  await fs.copyFile(new URL('../../assets/fonts/imported/Xiaolai/Xiaolai-Regular.ttf', import.meta.url),
    path.join(fonts, 'fonts', 'Xiaolai', 'Xiaolai-Regular.ttf'));
  await fs.mkdir(path.join(fonts, 'fonts', 'Excalifont'));
  await fs.copyFile(new URL('../../assets/fonts/imported/Excalifont/Excalifont-Regular.ttf', import.meta.url),
    path.join(fonts, 'fonts', 'Excalifont', 'Excalifont-Regular.ttf'));
}
