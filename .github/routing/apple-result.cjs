// Only observe a default-branch workflow_run. A PR artifact, status or job
// from another attempt is never proof that the local validation succeeded.
module.exports = async function observe({github, context, core, role, base,
  sleep = ms => new Promise(resolve => setTimeout(resolve, ms))}) {
  const api = github.rest.actions
  const repo = context.repo
  const file = 'pr-apple-controller.yml'
  const title = 'Apple request ' + context.runId
  let run
  for (let i = 0; i < 100; ++i) {
    const {data} = await api.listWorkflowRuns({...repo, workflow_id:file, event:'workflow_run',
      head_sha:base, branch:'main', per_page:100})
    const matches = data.workflow_runs.filter(r => r.display_title === title)
    if (matches.length > 1) throw Error('Ambiguous controller')
    run = matches[0]
    if (run) break
    await sleep(15000)
  }
  if (!run || run.event !== 'workflow_run' || run.head_sha !== base ||
      run.head_branch !== 'main' || run.path !== '.github/workflows/'+file ||
      run.run_attempt !== 1 || run.head_repository?.full_name !== 'Mostorm-Labs/axiom')
    throw Error('Missing or untrusted Apple controller')
  core.info(run.html_url)
  for (;;) {
    const {data:{jobs}} = await api.listJobsForWorkflowRunAttempt({...repo,
      run_id:run.id, attempt_number:1, per_page:100})
    const selected = jobs.filter(job => job.name === 'Route '+role+' '+context.sha)
    if (selected.length > 1) throw Error('Duplicate route')
    const job = selected[0]
    if (job?.status === 'completed') {
      if (job.run_id !== run.id || job.run_attempt !== 1 || job.head_sha !== base ||
          job.conclusion !== 'success') throw Error('Apple route failed')
      const passed = name => job.steps.some(s => s.name === name && s.conclusion === 'success')
      const local = passed('Verified on isolated PR Mac')
      const hosted = passed('Confirmed unassigned cancellation')
      if (local === hosted) throw Error('Invalid execution decision')
      return local ? 'local' : 'hosted'
    }
    if (!job) {
      const {data} = await api.getWorkflowRun({...repo,run_id:run.id})
      if (data.status === 'completed') throw Error('Missing Apple route')
    }
    await sleep(20000)
  }
}
