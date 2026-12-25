"""Validate provenance for a manual protocol publication-only retry."""
import json,re,subprocess,sys
REPOSITORY='Mostorm-Labs/axiom'
def verify(run,jobs,run_id,revision):
 if not re.fullmatch(r'[1-9][0-9]*',run_id) or not re.fullmatch(r'[0-9a-f]{40}',revision):raise ValueError('invalid source run or revision')
 if run.get('id')!=int(run_id) or run.get('path')!='.github/workflows/sdk-preview-release.yml' or run.get('head_sha')!=revision or run.get('status')!='completed' or run.get('run_attempt')!=1 or run.get('event') not in ('push','workflow_dispatch') or run.get('head_repository',{}).get('full_name')!=REPOSITORY:raise ValueError('source run identity is not eligible')
 candidates=[j for j in jobs if j.get('name') in ('protocol-candidate','sdk / protocol-candidate')]
 if len(candidates)!=1 or candidates[0].get('status')!='completed' or candidates[0].get('conclusion')!='success':raise ValueError('source protocol candidate is not verified')
def gh(*args):return json.loads(subprocess.check_output(['gh','api',*args],text=True))
def main():
 run_id,revision=sys.argv[1:];run=gh(f'repos/{REPOSITORY}/actions/runs/{run_id}/attempts/1');jobs=gh(f'repos/{REPOSITORY}/actions/runs/{run_id}/attempts/1/jobs?per_page=100')['jobs'];verify(run,jobs,run_id,revision);print(run['run_number'])
if __name__=='__main__':main()
