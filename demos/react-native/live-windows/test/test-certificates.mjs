import {execFileSync} from 'node:child_process';
import {mkdtempSync,readFileSync,rmSync,writeFileSync} from 'node:fs';
import {tmpdir} from 'node:os';
import {join} from 'node:path';

export function createTestCertificates() {
  const dir = mkdtempSync(join(tmpdir(),'axiom-p1-tls-'));
  const run = (...args) => execFileSync('openssl',args,{cwd:dir,stdio:'ignore'});
  const load = name => readFileSync(join(dir,name));
  try {
    run('req','-x509','-newkey','rsa:2048','-nodes','-keyout','ca.key','-out','ca.crt','-days','1','-subj','/CN=Test CA');
    const issue = (name,extension) => {
      run('req','-newkey','rsa:2048','-nodes','-keyout',`${name}.key`,'-out',`${name}.csr`,'-subj',`/CN=${name}`);
      writeFileSync(join(dir,`${name}.ext`),extension);
      run('x509','-req','-in',`${name}.csr`,'-CA','ca.crt','-CAkey','ca.key','-CAcreateserial',
        '-out',`${name}.crt`,'-days','1','-extfile',`${name}.ext`);
    };
    issue('server','subjectAltName=DNS:localhost,IP:127.0.0.1\nextendedKeyUsage=serverAuth\n');
    issue('a','extendedKeyUsage=clientAuth\n'); issue('b','extendedKeyUsage=clientAuth\n');
    run('req','-x509','-newkey','rsa:2048','-nodes','-keyout','other.key','-out','other.crt','-days','1','-subj','/CN=Other');
    return {load,cleanup:()=>rmSync(dir,{recursive:true,force:true})};
  } catch (error) {rmSync(dir,{recursive:true,force:true});throw error;}
}
