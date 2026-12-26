// Only the registry check is external. The full regression belongs to this run.
module.exports = async function registryProof({github, context}) {
  const {repo, sha, actor, runId} = context
  const {actions} = github.rest
  const file = 'sdk-registry-check.yml'
  const {data} = await actions.listWorkflowRuns({...repo, workflow_id:file, branch:'main',
    event:'workflow_dispatch', head_sha:sha, per_page:100})
  const [pre] = data.workflow_runs.sort((a,b) => b.id - a.id)
  const {data: release} = await actions.getWorkflowRun({...repo,run_id:runId})
  const prefix = 'Axiom npm preflight / '
  if (!pre || pre.path !== '.github/workflows/' + file || pre.event !== 'workflow_dispatch' ||
      pre.head_sha !== sha || pre.head_branch !== 'main' || pre.repository?.id !== 1306396623 ||
      pre.head_repository?.id !== 1306396623 || pre.actor?.login !== actor ||
      pre.triggering_actor?.login !== actor || pre.run_attempt !== 1 ||
      pre.status !== 'completed' || pre.conclusion !== 'success' || !pre.display_title?.startsWith(prefix) ||
      !(pre.id < runId && Date.parse(pre.updated_at) <= Date.parse(release.created_at)))
    throw Error('Missing authorized registry preflight before this release')
  const {data: page} = await actions.listJobsForWorkflowRun({...repo,run_id:pre.id,per_page:100})
  const [job] = page.jobs
  if (page.total_count !== 1 || page.jobs.length !== 1 || job.name !== 'check' ||
      job.run_id !== pre.id || job.head_sha !== sha || job.run_attempt !== 1 || !(job.runner_id > 0) ||
      job.status !== 'completed' || job.conclusion !== 'success' ||
      !job.steps?.some(s => s.name === 'Check exact versions without publishing' && s.conclusion === 'success'))
    throw Error('Missing authenticated registry check')
  const first = pre.display_title.slice(prefix.length)
  // registry_preflight.py validates these exact versions again using the publisher.
  if (!/^(?:none|@mostorm\/axiom-(?:protocol|mcp)@[0-9.]+(?:,@mostorm\/axiom-(?:protocol|mcp)@[0-9.]+)?)$/.test(first))
    throw Error('Unexpected first publication scope')
  return first === 'none' ? '' : first
}
