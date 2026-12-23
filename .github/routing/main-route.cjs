// Only the trusted main controller can cancel an unassigned sibling run.
module.exports = async function route({github, context, core, platform, createdAt, now = Date.now,
  sleep = ms => new Promise(resolve => setTimeout(resolve, ms))}) {
  const [runnerId, runnerName] = {mac:[490,'mac-ci-arm64-02'], win:[463,'windows-ci-02']}[platform]
  const api = github.rest.actions
  const repo = context.repo
  const filename = 'main-local-' + platform + '.yml'
  const deadline = now() + 180000
  let run
  while (!run && now() < deadline) {
    const {data} = await api.listWorkflowRuns({...repo, workflow_id:filename, branch:'main',
      event:'push', head_sha:context.sha, per_page:100})
    const matches = data.workflow_runs.filter(r => r.path === '.github/workflows/'+filename &&
      r.event === 'push' && r.head_branch === 'main' && r.head_sha === context.sha &&
      r.head_repository?.full_name === 'Mostorm-Labs/axiom' && r.actor.login === 'luckievan' &&
      r.run_attempt === 1 && Date.parse(r.created_at) >= Date.parse(createdAt) - 60000)
    if (matches.length > 1) throw Error('Ambiguous local run')
    run = matches[0]
    if (!run) await sleep(10000)
  }
  if (!run) return 'hosted'
  core.info(run.html_url)
  const request = {...repo, run_id:run.id}
  let assigned = false
  let cancelling = false
  while (true) {
    const {data:{jobs}} = await api.listJobsForWorkflowRun(request)
    if (jobs.length > 1) throw Error('Unexpected local job count')
    const job = jobs[0]
    if (job?.runner_id) {
      if (job.runner_id !== runnerId || job.runner_name !== runnerName) throw Error('Unexpected runner')
      assigned = true
    }
    if (job?.status === 'completed') {
      if (assigned && job.conclusion === 'success') return 'local'
      if (cancelling && !assigned && job.conclusion === 'cancelled') return 'hosted'
      throw Error('Local check did not pass: '+job.conclusion)
    }
    if (!assigned && now() >= deadline) {
      if (!cancelling && job?.status === 'queued') {
        await api.cancelWorkflowRun(request)
        cancelling = true
      }
      if (now() >= deadline + 90000) throw Error('Unable to confirm unassigned cancellation')
    }
    await sleep(assigned ? 30000 : 10000)
  }
}
