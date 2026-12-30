// Metadata may reference only a completed original Linux-policy verification.
// Serialisation is an optimisation. Recheck the live PR and attempt before use.
module.exports = async function equivalent({github, context}) {
  const repo = context.repo
  const pr = context.payload.pull_request
  const id = 1306396623
  const branch = pr.base.ref
  const path = '.github/workflows/pr-gate.yml'
  if (context.payload.action !== 'edited' || context.payload.changes?.base ||
      !['main', 'integration/axiom-w10-w24'].includes(branch) ||
      pr.head.repo?.id !== id || pr.base.repo?.id !== id || pr.draft !== false ||
      context.payload.repository.id !== id || pr.merge_commit_sha !== context.sha) return ''
  const {actions, pulls} = github.rest
  const title = '#' + pr.number + ' ' + branch + ' ' + pr.base.sha + ' ' + context.sha + ' ' + pr.changed_files + ' linux'
  const get = async run_id => (await actions.getWorkflowRun({...repo,run_id})).data
  const current = await get(context.runId)
  function valid(r) {
    const link = r.pull_requests?.length === 1 && r.pull_requests[0]
    return link && link.id === pr.id && link.number === pr.number &&
      link.base?.repo?.id === id && link.head?.repo?.id === id &&
      link.base.ref === branch && link.head.sha === pr.head.sha &&
      r.repository?.id === id && r.head_repository?.id === id &&
      r.path === path && r.workflow_id === current.workflow_id && r.event === 'pull_request' &&
      r.head_sha === pr.head.sha && r.run_attempt === 1 && r.actor?.id === context.payload.sender.id &&
      r.triggering_actor?.id === r.actor.id
  }
  if (!valid(current) || current.display_title !== 'metadata ' + title) return ''
  const {data} = await actions.listWorkflowRuns({...repo, workflow_id:current.workflow_id,
    event:'pull_request', head_sha:pr.head.sha, per_page:100})
  if (data.total_count !== data.workflow_runs.length) return ''
  const previous = data.workflow_runs.filter(r => r.id !== current.id &&
    r.display_title.split(' ')[1] === '#' + pr.number).sort((a,b) => b.id-a.id)
  // An intervening failed, superseded or in-flight run invalidates older evidence.
  const success = r => valid(r) && r.status === 'completed' && r.conclusion === 'success'
  let last
  for (const r of previous) {
    if (r.id >= current.id || !success(r)) return ''
    if (r.display_title === 'metadata ' + title) continue
    if (r.display_title !== 'verify ' + title) return ''
    last = r
    break
  }
  if (!last) return ''
  const jobs = []
  let total
  do {
    const page = await actions.listJobsForWorkflowRunAttempt({...repo,run_id:last.id,
      attempt_number:1,per_page:100,page:1 + jobs.length / 100})
    total ??= page.data.total_count
    if (page.data.total_count !== total || page.data.jobs.length !== Math.min(100,total-jobs.length)) return ''
    jobs.push(...page.data.jobs)
  } while (jobs.length < total)
  if (new Set(jobs.map(j=>j.id)).size !== total ||
      jobs.some(j=>j.run_id !== last.id || !['success','skipped'].includes(j.conclusion))) return ''
  const gates = jobs.filter(j=>j.name === 'pr-gate')
  if (gates.length !== 1 || !gates[0].runner_id || gates[0].conclusion !== 'success' ||
      !gates[0].steps.some(s=>s.name === 'Validate selected jobs' && s.conclusion === 'success')) return ''
  const live = (await pulls.get({...repo,pull_number:pr.number})).data
  const fresh = await get(last.id)
  if (live.state !== 'open' || live.draft !== false || live.id !== pr.id ||
      live.head.repo?.id !== id || live.base.repo?.id !== id || live.head.sha !== pr.head.sha || live.base.sha !== pr.base.sha || live.base.ref !== branch ||
      live.merge_commit_sha !== context.sha || !success(fresh) || fresh.display_title !== last.display_title) return ''
  return String(last.id)
}

// A matching head alone does not identify the merge tested by this run.
module.exports.requireCurrent = async function requireCurrent({github, context}) {
  const pr = context.payload.pull_request
  // The PR snapshot can lag a push to its base branch.
  const [{data: live}, {data: base}] = await Promise.all([
    github.rest.pulls.get({...context.repo, pull_number: pr.number}),
    github.rest.git.getRef({...context.repo, ref: 'heads/' + pr.base.ref}),
  ])
  if (base.object.sha !== pr.base.sha || live.state !== 'open' || live.draft !== false || live.id !== pr.id ||
      live.number !== pr.number || !live.head.repo || !live.base.repo ||
      live.head.repo.id !== pr.head.repo.id || live.base.repo.id !== pr.base.repo.id ||
      live.head.sha !== pr.head.sha || live.base.sha !== pr.base.sha ||
      live.base.ref !== pr.base.ref || live.merge_commit_sha !== context.sha)
    throw Error('PR no longer matches the tested merge')
}
