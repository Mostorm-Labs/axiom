// Read-only. Only metadata events may consume a completed, non-forwarded gate.
module.exports = async function equivalent({github, context}) {
  const pr = context.payload.pull_request
  const repo = context.repo
  if (context.payload.action !== 'edited' || context.payload.changes?.base ||
      pr.head.repo.id !== 1306396623 || pr.base.ref !== 'main') return ''
  const api = github.rest.actions
  const {data:current} = await api.getWorkflowRun({...repo, run_id:context.runId})
  if (current.run_attempt !== 1 || current.head_sha !== pr.head.sha ||
      !current.display_title.startsWith('metadata ')) return ''
  const title = current.display_title.replace(/^metadata /, 'verify ')
  const {data} = await api.listWorkflowRuns({...repo, workflow_id:current.workflow_id,
    event:'pull_request', head_sha:pr.head.sha, per_page:100})
  // Never search past a newer failure or an ambiguous, truncated result.
  if (data.total_count !== data.workflow_runs.length) return ''
  const last = data.workflow_runs.filter(r => r.id < current.id && r.display_title === title)
    .sort((a,b) => b.id-a.id)[0]
  if (!last || last.path !== current.path || last.event !== 'pull_request' ||
      last.head_sha !== pr.head.sha || last.head_repository?.id !== pr.head.repo.id ||
      last.actor.id !== current.actor.id || last.run_attempt !== 1 ||
      last.status !== 'completed' || last.conclusion !== 'success') return ''
  const {data:results} = await api.listJobsForWorkflowRunAttempt({...repo,run_id:last.id,
    attempt_number:1,per_page:100})
  const gates = results.jobs.filter(j => j.name === 'pr-gate')
  if (results.total_count !== results.jobs.length || gates.length !== 1 ||
      gates[0].conclusion !== 'success' || !gates[0].runner_id ||
      !gates[0].steps.some(s => s.name === 'Validate selected jobs' && s.conclusion === 'success')) return ''
  return String(last.id)
}
