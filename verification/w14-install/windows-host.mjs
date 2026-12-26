// Keep a separate, matching ICU-bearing Python host per installed Native SDK.
import {execFileSync} from 'node:child_process';
import path from 'node:path';

export async function privateDirectory(directory) {
  execFileSync('python3.exe', ['-I', '-B', '-S', '-c',
    'import os,sys;os.mkdir(sys.argv[1],0o700)', directory], {windowsHide:true});
}

export function hostEnvironment(sdk, home) {
  const runtime = path.join(sdk, '..', path.basename(sdk) + '-python');
  return {SystemRoot:process.env.SystemRoot, PATH:runtime + path.delimiter + process.env.PATH,
    USERPROFILE:home, HOME:home, LOCALAPPDATA:home, APPDATA:home, TEMP:home, TMP:home};
}
