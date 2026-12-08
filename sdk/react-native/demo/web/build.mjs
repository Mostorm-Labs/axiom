import {access, copyFile, cp} from 'node:fs/promises';
import path from 'node:path';
import {fileURLToPath} from 'node:url';
import {build} from 'esbuild';

const [sdkPath, outputPath] = process.argv.slice(2);
if (!sdkPath || !outputPath) {
  throw new Error('Usage: npm run build -- <installed Web SDK directory> <site directory>');
}

const demoPath = fileURLToPath(new URL('.', import.meta.url));
const sdk = path.resolve(sdkPath);
const output = path.resolve(outputPath);
await Promise.all(['axiom.mjs', 'axiom.d.mts', 'axiom.wasm', 'axiom.data', 'example.html'].map(
  file => access(path.join(sdk, file))));
await cp(sdk, output, {recursive: true});

await build({
  absWorkingDir: demoPath,
  entryPoints: ['main.tsx'],
  outfile: path.join(output, 'rn-web.js'),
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
});
await copyFile(path.join(demoPath, 'index.html'), path.join(output, 'rn-web.html'));
