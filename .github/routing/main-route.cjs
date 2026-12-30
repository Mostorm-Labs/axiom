// Only cancel the exact unassigned child dispatched by this SDK regression.
module.exports = async function route({github, context, core, platform, policy = process.env.MAC_POLICY || 'local-first', now = Date.now,
  sleep = ms => new Promise(resolve => setTimeout(resolve, ms))}) {
  const runners = {
    mac: new Map([[490,'mac-ci-arm64-02'], [666,'mac-ci-arm64-03-Gin']]),
    win: new Map([[463,'windows-ci-02']])
  }[platform]
  const api = github.rest.actions
  const repo = context.repo
  const filename = 'main-local-' + platform + '.yml'
  if (policy === 'hosted') return 'hosted'
  if (platform === 'mac') {
    if (policy === 'auto' && /^[0-3]/.test(context.sha)) return 'hosted'
    if (!['02','03','local-first','auto'].includes(policy)) throw Error('Unknown Mac policy')
  }
  // Never replay an ambiguous dispatch or adopt a sibling from another SDK run.
  const parent = String(context.runId)
  const {data:receipt} = await github.request('POST /repos/{owner}/{repo}/actions/workflows/{workflow_id}/dispatches', {
    ...repo, workflow_id: filename, ref:'main', inputs:{parent, revision:context.sha, tag:context.ref.slice(10)},
    headers:{'X-GitHub-Api-Version':'2026-03-10'}
  })
  const id = receipt?.workflow_run_id
  if (!Number.isSafeInteger(id) || id <= 0) throw Error('Missing dispatch receipt')
  // New workflow IDs can take a few seconds to become visible. Retry only reads.
  async function read(fetch) {
    for (let n = 0; ; n++) {
      try { return await fetch() }
      catch (error) {
        if (n >= 3 || !(error.status === 404 || error.status >= 500)) throw error
        await sleep(2000 * (n + 1))
      }
    }
  }
  const {data:run} = await read(() => api.getWorkflowRun({...repo, run_id:id}))
  if (run.id !== id || run.path !== '.github/workflows/'+filename || run.display_title !== 'SDK regression '+parent ||
      run.event !== 'workflow_dispatch' || run.head_branch !== 'main' || run.head_sha !== context.sha ||
      run.head_repository?.full_name !== 'Mostorm-Labs/axiom' || run.head_repository.id !== 1306396623 ||
      run.actor.login !== 'github-actions[bot]' || run.triggering_actor?.login !== run.actor.login ||
      run.run_attempt !== 1) throw Error('Unexpected regression source')
  let deadline = now() + (platform === 'mac' ? 300000 : 180000)
  core.info(run.html_url)
  const request = {...repo, run_id:run.id}
  let candidate
  let assigned = null
  let cancelling = false
  while (true) {
    const {data:{jobs,total_count}} = await read(() => api.listJobsForWorkflowRun(request))
    if (total_count !== jobs.length || jobs.length > 1) throw Error('Unexpected local job count')
    const job = jobs[0]
    if (job) {
      if (!Number.isSafeInteger(job.id) || job.id <= 0 || (candidate && candidate !== job.id))
        throw Error('Unexpected job replacement')
      candidate = job.id
      if (job.run_id !== id || job.run_attempt !== 1 || job.name !== 'verify' ||
          job.head_sha !== context.sha || job.head_branch !== 'main') throw Error('Unexpected child job')
      if (job.created_at) deadline = Date.parse(job.created_at) + (platform === 'mac' ? 300000 : 180000)
      if (!job.runner_id && (job.runner_id !== 0 || !Array.isArray(job.steps) || job.steps.length || job.runner_name || job.runner_group_id || job.runner_group_name || job.status === 'in_progress'))
        throw Error('Unexpected partial assignment')
    }
    if (job?.runner_id) {
      if (!runners.has(job.runner_id) || runners.get(job.runner_id) !== job.runner_name ||
          (assigned && assigned !== job.runner_id)) throw Error('Unexpected runner')
      if (platform === 'mac' && (job.runner_group_id !== 1 ||
          job.runner_group_name?.toLowerCase() !== 'default' ||
          (policy === '02' && job.runner_id !== 490) || (policy === '03' && job.runner_id !== 666) ||
          (policy === '02' && !job.labels?.includes('axiom-delivery-490')) ||
          (policy === '03' && !job.labels?.includes('mac-ci-arm64-03')) ||
          !['self-hosted','macOS','ARM64'].every(label => job.labels?.includes(label))))
        throw Error('Unexpected main Mac job')
      assigned = job.runner_id
    }
    if (job?.status === 'completed') {
      if (assigned && job.runner_id === assigned && job.conclusion === 'success') return 'local'
      if (cancelling && !assigned && job.conclusion === 'cancelled') {
        const {data:end} = await read(() => api.getWorkflowRun(request))
        if (end.id !== id || end.run_attempt !== 1 || end.head_sha !== context.sha ||
            end.path !== run.path || end.status !== 'completed' || end.conclusion !== 'cancelled')
          throw Error('Unable to confirm unassigned cancellation')
        return 'hosted'
      }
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
