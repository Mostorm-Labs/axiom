import {access, copyFile, cp, mkdir, mkdtemp, realpath, rm} from 'node:fs/promises';
import path from 'node:path';
import {fileURLToPath} from 'node:url';
import {build, context} from 'esbuild';

const [first, outputPath] = process.argv.slice(2);
const preview = first === '--preview';
const sdkPath = preview ? process.env.AXIOM_WEB_SDK_DIR : first;
if (preview && !sdkPath) throw new Error('Set AXIOM_WEB_SDK_DIR to the installed Web SDK js directory.');
if (!preview && (!sdkPath || !outputPath)) {
  throw new Error('Usage: npm run build -- <installed Web SDK directory> <site directory>');
}

const demoPath = fileURLToPath(new URL('.', import.meta.url));
const root = preview ? process.env.INIT_CWD ?? process.cwd() : process.cwd();
const sdk = await realpath(path.resolve(root, sdkPath));
await Promise.all(['axiom.mjs', 'axiom.d.mts', 'axiom.wasm', 'example.html'].map(
  file => access(path.join(sdk, file))));

const options = {
  absWorkingDir: demoPath,
  entryPoints: ['main.tsx'],
  bundle: true,
  target: 'es2022',
  format: 'esm',
  minify: true,
  nodePaths: [path.join(demoPath, 'node_modules')],
  alias: {'react-native': 'react-native-web'},
  define: {'process.env.NODE_ENV': '"production"'},
  plugins: [{
    name: 'axiom-demo-platform',
    setup(builder) {
      builder.onResolve({filter: /^\.\/src\/demo-platform$/}, () => ({
        path: path.join(demoPath, 'platform.tsx'),
      }));
    },
  }],
};

async function stage(output) {
  await cp(sdk, output, {recursive: true});
  const fonts = path.resolve(demoPath, '../../../../assets/fonts');
  const fontAssets = path.join(output, 'font-assets');
  await mkdir(fontAssets, {recursive: true});
  await cp(path.join(fonts, 'imported'), path.join(fontAssets, 'fonts'), {recursive: true, force: false});
  for (const [source, target] of [
    ['NotoSansCJKsc-Regular.otf', 'axiom-font.otf'], ['resource.json', 'noto-font.json'],
    ['LICENSE.txt', 'axiom-font.LICENSE.txt'], ['NOTICE.txt', 'axiom-font.NOTICE.txt'],
  ]) {
    await copyFile(path.join(fonts, 'noto-sans-cjk-sc', source), path.join(fontAssets, target));
  }
  await copyFile(path.join(demoPath, 'index.html'), path.join(output, 'rn-web.html'));
  return {...options, outfile: path.join(output, 'rn-web.js')};
}

function inside(dir, file) {
  const relative = path.relative(dir, file);
  return relative === '' || (!path.isAbsolute(relative) && relative.split(path.sep)[0] !== '..');
}

if (!preview) {
  await build(await stage(path.resolve(outputPath)));
} else {
  const {AXIOM_DEMO_TLS_CERT: cert, AXIOM_DEMO_TLS_KEY: key, AXIOM_RN_WEB_PORT: portValue = '4512'} = process.env;
  if (!cert || !key) throw new Error('Set AXIOM_DEMO_TLS_CERT and AXIOM_DEMO_TLS_KEY for LAN HTTPS.');
  const port = Number(portValue);
  if (!Number.isInteger(port) || port < 1 || port > 65535) throw new Error('AXIOM_RN_WEB_PORT must be a valid port.');
  const [certfile, keyfile] = await Promise.all([cert, key].map(file => realpath(path.resolve(root, file))));
  if (inside(sdk, keyfile)) throw new Error('Keep the TLS private key outside the served SDK directory.');
  const previews = path.resolve(demoPath, '../../../../out/rn-web-demo');
  await mkdir(previews, {recursive: true});
  const output = await mkdtemp(path.join(previews, 'preview-'));
  let project;
  const stopping = new Promise(resolve => {
    process.once('SIGINT', resolve);
    process.once('SIGTERM', resolve);
  });
  try {
    project = await context({
      ...await stage(output),
      footer: {js: "new EventSource('/esbuild').addEventListener('change', () => location.reload());"},
    });
    await project.watch();
    const server = await project.serve({host: '0.0.0.0', port, certfile, keyfile, servedir: output});
    for (const host of server.hosts) console.log(`https://${host}:${server.port}/rn-web.html`);
    await stopping;
  } finally {
    await project?.dispose();
    await rm(output, {recursive: true, force: true});
  }
}
