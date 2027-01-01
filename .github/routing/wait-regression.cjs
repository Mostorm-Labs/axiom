// Read-only prospective guard for a producer waiting on its sibling regression.
// Caller must already have validated the protected main control workflow.
module.exports = async function waitRegression({github, context, build, sleep, rounds=120, auto=false, attempt=1, triggeringActor=context.actor}) {
  const repo = context.repo
  const {ref, sha, runId, actor, eventName} = context
  if (repo.owner !== 'Mostorm-Labs' || repo.repo !== 'axiom' ||
      !(eventName === 'push' || (auto && eventName === 'workflow_dispatch')) ||
      typeof auto !== 'boolean' || (!auto && actor !== 'luckievan') ||
      (auto && !/^[A-Za-z0-9](?:[A-Za-z0-9-]{0,37}[A-Za-z0-9])?$/.test(actor || '')) ||
      !/^refs\/tags\/v(?:0|[1-9]\d*)(?:\.(?:0|[1-9]\d*)){2}(?:-rc\.[1-9][0-9]*)?$/.test(ref) ||
      (ref.includes('-rc.') && (!auto || eventName !== 'push' || attempt !== 1)) ||
      !/^[a-f0-9]{40}$/.test(sha) || !Number.isSafeInteger(runId) || runId < 1 ||
      !Number.isSafeInteger(build) || build < 1 || !Number.isSafeInteger(attempt) || attempt < 1 ||
      (!auto && (attempt !== 1 || triggeringActor !== actor)) ||
      !/^[A-Za-z0-9](?:[A-Za-z0-9-]{0,37}[A-Za-z0-9])?$/.test(triggeringActor || '') || !Number.isInteger(rounds) || rounds < 1 || rounds > 120)
    throw Error('Untrusted regression request')
  const actions = github.rest.actions
  function checkRun(run) {
    if (run.id !== runId || run.path !== '.github/workflows/sdk-preview-release.yml' || run.event !== eventName ||
        run.run_attempt !== attempt || run.run_number !== build || run.head_sha !== sha || run.head_branch !== ref.slice(10) ||
        run.repository?.id !== 1306396623 || run.head_repository?.id !== 1306396623 ||
        run.actor?.login !== actor || run.triggering_actor?.login !== triggeringActor ||
        !['queued','in_progress'].includes(run.status))
      throw Error('Release run no longer matches')
  }
  async function readProof() {
    const {data: run} = await actions.getWorkflowRun({...repo, run_id:runId})
    checkRun(run)
    const jobs = []
    let total
    do {
      const {data} = await actions.listJobsForWorkflowRunAttempt({...repo, run_id:runId, attempt_number:attempt,
        per_page:100, page:1 + jobs.length/100})
      total ??= data.total_count
      if (!Number.isInteger(total) || total < 0 || data.total_count !== total ||
          data.jobs.length !== Math.min(100,total-jobs.length)) {
        return
      }
      jobs.push(...data.jobs)
    } while (jobs.length < total)
    if (new Set(jobs.map(job=>job.id)).size !== jobs.length) throw Error('Duplicate job identity')
    const matches = jobs.filter(job=>job.name === 'sdk / regression-proof')
    if (matches.length > 1) throw Error('Ambiguous regression proof')
    if (matches.length) {
      const job = matches[0]
      if (job.run_id !== runId || job.run_attempt !== attempt || job.head_sha !== sha) throw Error('Unrelated regression proof')
      if (job.status === 'completed') {
        const steps = job.steps.filter(step=>step.name === 'Bind regression to this SDK candidate')
        if (job.conclusion !== 'success' || !job.runner_id || steps.length !== 1 ||
            steps[0].status !== 'completed' || steps[0].conclusion !== 'success')
          throw Error('Regression failed or was cancelled')
        const {data:tag} = await github.rest.repos.getCommit({...repo, ref})
        const {data:main} = await github.rest.repos.getCommit({...repo, ref:'refs/heads/main'})
        if (tag.sha !== sha) throw Error('Tag changed')
        if (main.sha !== sha) {
          if (!auto) throw Error('Main changed')
          const {data:comparison} = await github.rest.repos.compareCommitsWithBasehead({
            ...repo, basehead:`${sha}...${main.sha}`, per_page:1
          })
          if (comparison.status !== 'ahead' || comparison.base_commit.sha !== sha ||
              comparison.merge_base_commit.sha !== sha) throw Error('Candidate left main')
        }
        const {data: current} = await actions.getWorkflowRun({...repo, run_id:runId})
        checkRun(current)
        return ['common', runId, attempt, sha, ref].join(':')
      }
      if (!['queued','in_progress','waiting','requested','pending'].includes(job.status))
        throw Error('Unexpected regression state')
    }
  }
  // One budget for the entire guard. Discard partial pages and recheck the
  // live run on each retry, including an interrupted final read before signing.
  const backoff = [2000, 5000]
  for (let poll=0; poll<rounds;) {
    let proof
    try {
      proof = await readProof()
    } catch (error) {
      if (error?.request?.method !== 'GET' || ![408,500,502,503,504].includes(error.status) ||
          !backoff.length) throw error
      await sleep(backoff.shift())
      continue
    }
    if (proof) return proof
    if (++poll < rounds) await sleep(30000)
  }
  throw Error('Regression proof deadline expired')
}
