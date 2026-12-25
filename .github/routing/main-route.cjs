// Only the trusted main controller can cancel an unassigned sibling run.
module.exports = async function route({github, context, core, platform, createdAt, now = Date.now,
  sleep = ms => new Promise(resolve => setTimeout(resolve, ms))}) {
  const runners = {
    mac: new Map([[490,'mac-ci-arm64-02'], [666,'mac-ci-arm64-03-Gin']]),
    win: new Map([[463,'windows-ci-02']])
  }[platform]
  const api = github.rest.actions
  const repo = context.repo
  const filename = 'main-local-' + platform + '.yml'
  let deadline = now() + (platform === 'mac' ? 300000 : 180000)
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
  if (!run && platform === 'mac') throw Error('Missing main Mac run')
  if (!run) return 'hosted'
  if (platform === 'mac' && (run.head_repository.id !== 1306396623 ||
      run.triggering_actor?.login !== run.actor.login)) throw Error('Unexpected main Mac source')
  core.info(run.html_url)
  const request = {...repo, run_id:run.id}
  let assigned = null
  let cancelling = false
  while (true) {
    const {data:{jobs}} = await api.listJobsForWorkflowRun(request)
    if (jobs.length > 1) throw Error('Unexpected local job count')
    const job = jobs[0]
    if (platform === 'mac' && job) {
      if (job.created_at) deadline = Date.parse(job.created_at) + 300000
      if (!job.runner_id && (job.steps?.length || job.runner_name || job.status === 'in_progress'))
        throw Error('Unexpected partial Mac assignment')
      if (!assigned && !job.runner_id && job.status === 'completed' && job.conclusion === 'skipped')
        return 'hosted'
    }
    if (job?.runner_id) {
      if (!runners.has(job.runner_id) || runners.get(job.runner_id) !== job.runner_name ||
          (assigned && assigned !== job.runner_id)) throw Error('Unexpected runner')
      if (platform === 'mac' && (job.runner_group_id !== 1 ||
          job.runner_group_name?.toLowerCase() !== 'default' ||
          job.run_id !== run.id || job.run_attempt !== 1 || job.name !== 'verify' ||
          job.head_sha !== context.sha || job.head_branch !== 'main' ||
          !['self-hosted','macOS','ARM64'].every(label => job.labels?.includes(label))))
        throw Error('Unexpected main Mac job')
      assigned = job.runner_id
    }
    if (job?.status === 'completed') {
      if (assigned && job.runner_id === assigned && job.conclusion === 'success') return 'local'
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
