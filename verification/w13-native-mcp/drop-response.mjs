// Test-only stdio relay: forward one save request and discard its response.
import {spawn} from 'node:child_process';
import {createInterface} from 'node:readline';
import {appendFileSync} from 'node:fs';
const [log, command, ...args] = process.argv.slice(2);
const child = spawn(command, args, {stdio:['pipe','pipe','inherit']});
let dropId;
createInterface({input:process.stdin}).on('line', line => {
  const msg=JSON.parse(line);
  if (msg.method === 'tools/call' && msg.params?.name === 'save_as') {
    if (dropId !== undefined) throw Error('unexpected repeated save');
    dropId=msg.id;
    appendFileSync(log,'forwarded save\n');
  }
  child.stdin.write(line+'\n');
}).on('close',()=>child.stdin.end());
createInterface({input:child.stdout}).on('line', line => {
  const msg=JSON.parse(line);
  if (dropId !== undefined && msg.id === dropId) {
    appendFileSync(log,'dropped save response\n');
    return;
  }
  process.stdout.write(line+'\n');
});
child.on('exit', code => {process.exitCode=code ?? 1;});
child.on('error', error => {console.error(error);process.exitCode=1;});
