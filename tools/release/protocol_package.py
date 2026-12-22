#!/usr/bin/env python3
"""Explicit local generation, checks, packing and opt-in protocol publication."""
import argparse,json,os,pathlib,shutil,subprocess,sys,tempfile,tarfile
ROOT=pathlib.Path(__file__).resolve().parents[2]; SRC=ROOT/'sdk/protocol'; PROTO=ROOT/'schema/axiom/v1/proto'; sys.path.insert(0,str(ROOT))
from tools.setup_build_environment import setup_environment

def run(*a,**kw):subprocess.run(list(map(str,a)),check=True,**kw)
def build_generated(dest):
 facts=setup_environment(core=False,semantic=True,target="native",offline=False);protoc=facts['environment']['AXIOM_PROTOC'];env=os.environ.copy();env['AXIOM_PROTOC']=protoc;env['AXIOM_TYPES_OUTPUT']=str(dest/'schema.d.mts')
 run(protoc,'--proto_path='+str(PROTO),'--include_imports','--descriptor_set_out='+str(dest/'descriptor.pb'),'auditoryworks/axiom/v1/operation.proto',cwd=ROOT)
 run('node',SRC/'generate-schema.cjs',dest/'descriptor.pb',dest/'schema.json',dest/'schema.mjs',cwd=ROOT)
 run(sys.executable,SRC/'generate-types.py',env=env,cwd=ROOT)
 shutil.copytree(PROTO,dest/'proto')
def check():
 with tempfile.TemporaryDirectory() as tmp:
  dest=pathlib.Path(tmp);build_generated(dest)
  for f in ['descriptor.pb','schema.json','schema.mjs','schema.d.mts']:
   if (dest/f).read_bytes()!=(SRC/f).read_bytes():raise SystemExit('generated file out of date: '+f)
  expected={p.relative_to(dest/'proto') for p in (dest/'proto').rglob('*.proto')};actual={p.relative_to(SRC/'proto') for p in (SRC/'proto').rglob('*.proto')}
  if expected!=actual or any((dest/'proto'/p).read_bytes()!=(SRC/'proto'/p).read_bytes() for p in expected):raise SystemExit('generated proto copy out of date')
 print('protocol generated artifacts match authoritative schema')
def pack(output,build_number):
 check();output.mkdir(parents=True,exist_ok=True);stage=output/'package'
 if stage.exists():raise SystemExit('output/package exists: choose a new output directory')
 stage.mkdir()
 for name in ['index.mjs','index.d.mts','schema.d.mts','schema.mjs','schema.json','descriptor.pb','package.json','README.md']:shutil.copy2(SRC/name,stage/name)
 shutil.copytree(SRC/'proto',stage/'proto')
 version=json.loads((ROOT/'sdk/version.json').read_text());package=json.loads((stage/'package.json').read_text());package['version']=version['version'];package['buildNumber']=build_number;(stage/'package.json').write_text(json.dumps(package,indent=2)+'\n')
 rev=subprocess.check_output(['git','rev-parse','HEAD'],cwd=ROOT,text=True).strip();dirty=bool(subprocess.check_output(['git','status','--porcelain'],cwd=ROOT,text=True).strip());(stage/'manifest.json').write_text(json.dumps({'sdkVersion':version['version']+'.'+str(build_number),'revision':rev,'dirty':dirty,'schemaVersion':1},indent=2)+'\n')
 run('npm','pack','--ignore-scripts','--pack-destination',output,cwd=stage)
 return output/('axiom-protocol-'+version['version']+'.tgz')
def main():
 p=argparse.ArgumentParser();p.add_argument('action',choices=['generate','check','pack','dry-run','publish']);p.add_argument('--output',type=pathlib.Path);p.add_argument('--tarball',type=pathlib.Path);p.add_argument('--confirm-package');p.add_argument('--build-number',type=int,default=0);a=p.parse_args()
 if a.build_number<0 or a.build_number>9007199254740991:raise SystemExit('invalid build number')
 if a.action=='generate':
  with tempfile.TemporaryDirectory() as tmp:
   dest=pathlib.Path(tmp);build_generated(dest)
   for f in ['descriptor.pb','schema.json','schema.mjs','schema.d.mts']:shutil.copy2(dest/f,SRC/f)
   for f in (dest/'proto').rglob('*.proto'):
    to=SRC/'proto'/f.relative_to(dest/'proto');to.parent.mkdir(parents=True,exist_ok=True);shutil.copy2(f,to)
  check()
 elif a.action=='check':check()
 elif a.action in ('pack','dry-run'):
  if not a.output:raise SystemExit('--output required')
  path=pack(a.output.resolve(),a.build_number)
  if a.action=='dry-run':run('npm','publish',path,'--dry-run','--ignore-scripts','--registry=http://npm.nearhub.cc/',cwd=ROOT)
 elif a.action=='publish':
  if not a.tarball or a.confirm_package!='@axiom/protocol' or os.environ.get('AXIOM_PROTOCOL_PUBLISH')!='1':raise SystemExit('explicit --tarball, --confirm-package @axiom/protocol and AXIOM_PROTOCOL_PUBLISH=1 required')
  check()
  version=json.loads((ROOT/'sdk/version.json').read_text())['version']
  with tarfile.open(a.tarball,'r:gz') as archive:
   names=archive.getnames()
   if len(names)!=len(set(names)) or any(not n.startswith('package/') or '..' in pathlib.PurePosixPath(n).parts for n in names):raise SystemExit('invalid archive paths')
   package=json.load(archive.extractfile('package/package.json'));manifest=json.load(archive.extractfile('package/manifest.json'))
   expected_rev=subprocess.check_output(['git','rev-parse','HEAD'],cwd=ROOT,text=True).strip()
   if package.get('name')!='@axiom/protocol' or package.get('version')!=version or package.get('private') is not False or package.get('scripts') or package.get('buildNumber',0)<1 or manifest.get('sdkVersion')!=version+'.'+str(package['buildNumber']) or manifest.get('revision')!=expected_rev or manifest.get('dirty') is not False:raise SystemExit('unqualified package identity')
   if package.get('dependencies')!={'protobufjs':'8.8.1','long':'5.3.2'}:raise SystemExit('unexpected dependencies')
   source_files=['index.mjs','index.d.mts','README.md','descriptor.pb','schema.json','schema.mjs','schema.d.mts']+[str(p.relative_to(SRC)) for p in (SRC/'proto').rglob('*.proto')]
   expected_names={'package/'+n for n in source_files}|{'package/package.json','package/manifest.json'}
   if set(names)!=expected_names or any(not x.isfile() for x in archive.getmembers()):raise SystemExit('unexpected archive contents')
   source_package=json.loads((SRC/'package.json').read_text());source_package['version']=version;source_package['buildNumber']=package['buildNumber']
   if package!=source_package:raise SystemExit('package metadata mismatch')
   for name in source_files:
    if archive.extractfile('package/'+name).read()!=(SRC/name).read_bytes():raise SystemExit('package content mismatch: '+name)
  run('npm','publish',a.tarball.resolve(),'--ignore-scripts','--tag=latest','--registry=http://npm.nearhub.cc/',cwd=ROOT)
if __name__=='__main__':main()
