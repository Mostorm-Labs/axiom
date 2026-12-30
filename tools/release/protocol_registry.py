"""Idempotent npm publication: exact tarball integrity or explicit failure."""
import base64,hashlib,json,os,re,subprocess,tempfile
from pathlib import Path
from tools.release.registry_preflight import latest_at_least
REGISTRY='https://npm.nearhub.cc/'
NAME='@mostorm/axiom-protocol'
def integrity(path):
 return 'sha512-'+base64.b64encode(hashlib.sha512(Path(path).read_bytes()).digest()).decode()
def npm(*args):
 with tempfile.TemporaryDirectory() as cache:
  return subprocess.run(['npm',*args,'--registry='+REGISTRY,'--prefer-online','--fetch-retries=0','--fetch-timeout=210000','--no-update-notifier','--logs-max=0','--cache='+cache,'--json'],text=True,stdout=subprocess.PIPE,stderr=subprocess.PIPE,timeout=240)
def get_json(*args):
 result=npm(*args)
 if result.returncode:
  for text in (result.stdout,result.stderr):
   try:
    error=json.loads(text)
    if error.get('error',{}).get('code')=='E404':return None
   except (ValueError,AttributeError):pass
  raise RuntimeError('npm registry query failed; publication state is unknown')
 try:value=json.loads(result.stdout)
 except ValueError as e:raise RuntimeError('invalid npm registry response') from e
 if value is None:raise RuntimeError('empty registry evidence')
 return value
def publish_exact(archive,version,tag,*,name=NAME,allow_first=True,recovery_tag=None,allow_newer_latest=False,allow_empty=False):
 if not os.environ.get('NODE_AUTH_TOKEN'):raise RuntimeError('npm credentials are unavailable')
 auth=npm('whoami')
 if auth.returncode:raise RuntimeError('npm authentication failed')
 expected=integrity(archive);spec=name+'@'+version;effective_tag=tag
 def verify():
  item=get_json('view',spec,'name','version','dist.integrity')
  if item is None:return False
  if not isinstance(item,dict) or item.get('name')!=name or item.get('version')!=version or item.get('dist.integrity')!=expected:raise RuntimeError('published version differs from candidate; refusing overwrite')
  tags=get_json('view',name,'dist-tags')
  if (not isinstance(tags,dict) or (tag=='latest' and not (latest_at_least(tags.get('latest'),version) if allow_newer_latest else tags.get('latest')==version))
      or (tag!='latest' and tags.get(tag)!=version)
      or (effective_tag!=tag and tags.get(effective_tag)!=version)):raise RuntimeError('published version matches but tag differs; refusing to change tag')
  return True
 if verify():return 'already-published-identical'
 # An exact-version 404 can conceal a package. Confirm visible parent metadata too.
 parent=get_json('view',name,'name','versions','dist-tags')
 if parent is None:
  if not allow_first or spec not in os.environ.get('FIRST_PUBLISH','').split(','):raise RuntimeError('unconfirmed first publication')
 elif (not isinstance(parent,dict) or parent.get('name')!=name or not isinstance(parent.get('versions'),list)
       or (not parent['versions'] and not allow_empty)
       or not all(isinstance(v,str) and v for v in parent['versions'])
       or version in parent['versions'] or not isinstance(parent.get('dist-tags'),dict)
       or (not parent['versions'] and parent['dist-tags'])
       or version in parent['dist-tags'].values()):raise RuntimeError('ambiguous registry absence')
 if parent is not None and parent['versions'] and tag=='latest' and allow_newer_latest:
  latest=parent['dist-tags'].get('latest')
  if not latest_at_least(latest,latest):raise RuntimeError('unverifiable latest tag')
  if latest_at_least(latest,version) and latest!=version:
   if not isinstance(recovery_tag,str) or not re.fullmatch(r'axiom-recovery-[1-9][0-9]*-[1-9][0-9]*',recovery_tag) or recovery_tag in parent['dist-tags']:raise RuntimeError('cannot safely preserve latest for older batch')
   effective_tag=recovery_tag
 result=npm('publish',str(archive),'--ignore-scripts','--access=restricted','--tag='+effective_tag)
 if result.returncode:
  if verify():return 'already-published-identical-after-race'
  raise RuntimeError('npm publish failed and exact version is absent')
 if not verify():raise RuntimeError('npm publish returned success but version is absent')
 return 'published-and-verified'
