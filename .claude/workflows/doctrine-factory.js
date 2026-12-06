export const meta = {
  name: 'doctrine-factory',
  description: 'Convert units from src/scratch/entity_demo/DOCTRINE_QUEUE.md one at a time: implement, gate, review, commit',
  whenToUse: 'When asked to run the doctrine factory. args: optional array of unit ids, e.g. ["N1", "S1"]; default is every open unit in queue order.',
  phases: [
    { title: 'Baseline', detail: 'record screenshots of the commit before the unit' },
    { title: 'Implement', detail: 'one agent converts the unit' },
    { title: 'Gate', detail: 'tools/doctrine_check.py check, run independently' },
    { title: 'Review', detail: 'a second agent reads only the diff and DOCTRINE.md' },
    { title: 'Commit', detail: 'commit the unit, or stash it and mark it blocked' },
  ],
}

// Units run strictly one after another: every unit edits update.c or main.cpp, so running two at
// once would only produce conflicts. The script stops at the first unit that cannot pass.

const ROOT = '/home/jpleona/CLionProjects/my_raylib_games'
const GAME = 'src/scratch/entity_demo'
const ALL_UNITS = ['N2', 'N5', 'N4', 'N3', 'S10', 'S11', 'S8', 'N6']
const units = Array.isArray(args) && args.length ? args : ALL_UNITS

const COMMON = `
You are working in the git repository ${ROOT}, on the branch doctrine-factory.
The rules are in ${GAME}/DOCTRINE.md. The work list is ${GAME}/DOCTRINE_QUEUE.md.
Hard rules for every step:
- Never touch or commit imgui.ini or ${GAME}/entity_demo.desktop.
- Never push, never switch branches, never use port 7777 (that is the user's running game).
- Do not run two instances of the gate at once.
`

const IMPLEMENT_SCHEMA = {
  type: 'object',
  properties: {
    status: { type: 'string', enum: ['done', 'blocked'] },
    summary: { type: 'string', description: 'What was moved where, in 2-4 sentences. If blocked, why.' },
    files: { type: 'array', items: { type: 'string' }, description: 'Repo-relative paths created or changed' },
    noticed: { type: 'array', items: { type: 'string' }, description: 'Things seen that are not part of this move (added to "Noticed, not queued")' },
  },
  required: ['status', 'summary', 'files'],
}

const GATE_SCHEMA = {
  type: 'object',
  properties: {
    passed: { type: 'boolean' },
    output: { type: 'string', description: 'The last 40 lines the gate printed, verbatim' },
  },
  required: ['passed', 'output'],
}

const REVIEW_SCHEMA = {
  type: 'object',
  properties: {
    findings: {
      type: 'array',
      items: {
        type: 'object',
        properties: {
          rule: { type: 'string', description: 'DOCTRINE.md rule number, or "behaviour" for a behaviour change' },
          file: { type: 'string' },
          line: { type: 'integer' },
          problem: { type: 'string' },
        },
        required: ['rule', 'file', 'problem'],
      },
    },
  },
  required: ['findings'],
}

const COMMIT_SCHEMA = {
  type: 'object',
  properties: { sha: { type: 'string' }, subject: { type: 'string' } },
  required: ['sha', 'subject'],
}

function implementPrompt(id, feedback) {
  return `${COMMON}
Task: convert queue unit ${id}.

1. Read ${GAME}/DOCTRINE.md in full, then the entry "${id}" in ${GAME}/DOCTRINE_QUEUE.md.
2. Read the two reference files: ${GAME}/non_entitys/sun_glints.c (a non-entity) and
   ${GAME}/trait_systems/base_models.c (a trait system), and how update.c and main.cpp call them.
3. CLASSIFY FIRST, before editing anything. Apply the rule 1 tests to the code the entry points
   at: is it core, a trait system, or a non-entity? A trait system must select its entities with
   HAS_TRAIT; code that acts on every entity is core and stays in update(). If the code does not
   fit the level the queue entry gives it, do not edit anything: return status "blocked" and say
   which level it really is and why. Never stretch a rule to make a piece fit.
   Then follow "Converting one unit" at the end of DOCTRINE.md. Function bodies move UNCHANGED: this is
   a reorganisation, not a rewrite. Update every caller (update.c, draw_imgui() and main() in
   main.cpp, lua_bindings.inc) and every comment that names the old location.
4. Remove from tools/doctrine_allow.json every global or static this unit eliminates.
5. While iterating run:  python3 tools/doctrine_check.py check --no-web --no-runtime
   When that passes, run the full gate once:  python3 tools/doctrine_check.py check
   It must print PASS. A baseline already exists; do not run "baseline".
6. Tick the entry in DOCTRINE_QUEUE.md: change "[ ]" to "[x]" in its heading. Add anything you
   noticed that is not part of the move to the "Noticed, not queued" list instead of fixing it.
7. Do NOT commit. Leave the changes in the working tree.

Helpers: check every function the moved code calls. If one reads the global ctx (rule 4), give
it the value as an explicit parameter, update all its callers, and list the field in the concept.
That is allowed in the same change; do not leave it as a "known deviation".

If the entry cannot be done without breaking a doctrine rule (the queue entry may say what to
watch for), stop, undo your partial edits with git (only files under src/ and tools/), and
return status "blocked" with the reason. Do not bend a rule to get it through.
${feedback ? `\nA previous attempt at this unit was rejected. Fix exactly these problems, then run the gate again:\n${feedback}\n` : ''}
Return the structured result.`
}

function gatePrompt(id) {
  return `${COMMON}
Run the gate for unit ${id} and report what it says. Do not edit any file.

  cd ${ROOT} && python3 tools/doctrine_check.py check

It takes a few minutes (builds, tests, launches the game on a test port). Return passed=true only
if the last line it prints is exactly PASS. Put the last 40 lines of its output in "output",
verbatim.`
}

function reviewPrompt(id) {
  return `${COMMON}
Review the uncommitted change for queue unit ${id}. You are a second pair of eyes: you were not
told how it was made. Do not edit any file.

1. Read ${GAME}/DOCTRINE.md and the entry "${id}" in ${GAME}/DOCTRINE_QUEUE.md.
2. Read the change:  git -C ${ROOT} status --short  and  git -C ${ROOT} diff  (new files are
   untracked: read them directly).
3. First check the classification (rule 1): is the moved code really the level it was filed
   under? A file in trait_systems/ must select its entities by a trait; if it acts on every
   entity it is core and should not have been moved at all. That is a rule 1 finding and it
   outweighs everything else.
   Then report every other place the change breaks a DOCTRINE.md rule. The mechanical ones are already
   checked by a script, so concentrate on what a script cannot see:
   - rule 8: does a moved body differ from the original in anything but the names the move
     requires (ctx.x instead of a global, the new parameter)? Compare old and new line by line.
     Any change in behaviour, order of operations, or a dropped line is a "behaviour" finding.
   - rule 5: does the concept list EVERY ctx field the function reads, with exact types, and
     nothing it does not read? Does each line have its comment?
   - rule 6: does a caller still gate the piece or fetch something for it?
   - rule 4: follow every helper the moved code calls into main.cpp. Does any read the global
     ctx? Then it must take that value as a parameter and the concept must list the field.
   - rule 4: names follow <name>_<verb> / system_<verb>_<what>; nothing uses the global ctx.
   - rule 7: did DECLARE_TRAIT tags move with their code?
   - rule 9: does the header say what the file is, what it reads and writes, how it is called?
   - stale comments elsewhere that still name the old location.
4. Only report real problems you can point at with file and line. An empty list is a fine answer.

Return the structured result.`
}

function commitPrompt(id, summary) {
  return `${COMMON}
Commit the finished change for queue unit ${id}. Do not edit source files.

1. git -C ${ROOT} status --short    (look at what is there)
2. Stage only the unit's files: everything changed or new under src/ and tools/ and
   .claude/, EXCEPT ${GAME}/entity_demo.desktop. Never stage imgui.ini.
3. Commit with this message (subject, blank line, body, blank line, trailer):

   doctrine: ${id} <a few words naming the unit>

   ${summary}

   Co-Authored-By: Claude Fable 5.2 <noreply@anthropic.com>

4. Return the short sha and the subject line.`
}

function blockPrompt(id, reason) {
  return `${COMMON}
Queue unit ${id} could not be completed. Put the tree back to the last commit WITHOUT losing the
attempt, then record why.

1. Stash the attempt (this keeps it; nothing is deleted):
   git -C ${ROOT} stash push -u -m "doctrine-factory: failed attempt at ${id}" -- src/mylibs tools ${GAME} ':!${GAME}/entity_demo.desktop'
   (If there is nothing to stash, carry on.)
2. In ${GAME}/DOCTRINE_QUEUE.md change the heading of entry ${id} from "[ ]" (or "[x]") to "[!]"
   and add one line under it:  "- Blocked: <reason>"  using this reason:
   ${reason}
3. Commit only that file:
   doctrine: ${id} blocked

   Co-Authored-By: Claude Fable 5.2 <noreply@anthropic.com>
4. Return the short sha and the subject line.`
}

const results = []

for (const id of units) {
  log(`unit ${id}: starting`)

  const base = await agent(
    `${COMMON}
Record the gate's baseline for the current commit, before unit ${id} is changed. Do not edit any file.

  cd ${ROOT} && git status --short && python3 tools/doctrine_check.py baseline

The working tree must have no changes under src/ or tools/ (imgui.ini and entity_demo.desktop do
not count). Return passed=true if the tree was clean there and the command printed
"baseline recorded" and PASS. Put the last 40 lines of output in "output".`,
    { label: `baseline:${id}`, phase: 'Baseline', schema: GATE_SCHEMA, effort: 'low' },
  )
  if (!base || !base.passed) {
    results.push({ id, outcome: 'stopped', reason: 'baseline failed or tree not clean', detail: base && base.output })
    log(`unit ${id}: baseline failed, stopping`)
    break
  }

  let feedback = ''
  let outcome = null
  let impl = null
  // attempt 1, then at most two repair rounds (one for the gate, one for the review)
  for (let round = 0; round < 3 && !outcome; round++) {
    impl = await agent(implementPrompt(id, feedback), {
      label: `implement:${id}${round ? `#${round + 1}` : ''}`,
      phase: 'Implement',
      schema: IMPLEMENT_SCHEMA,
    })
    if (!impl) {
      outcome = { id, outcome: 'blocked', reason: 'the implementing agent did not return' }
      break
    }
    if (impl.status === 'blocked') {
      outcome = { id, outcome: 'blocked', reason: impl.summary }
      break
    }

    const gate = await agent(gatePrompt(id), { label: `gate:${id}`, phase: 'Gate', schema: GATE_SCHEMA, effort: 'low' })
    if (!gate || !gate.passed) {
      feedback = `The gate failed:\n${gate ? gate.output : '(no output)'}`
      log(`unit ${id}: gate failed (round ${round + 1})`)
      continue
    }

    const review = await agent(reviewPrompt(id), { label: `review:${id}`, phase: 'Review', schema: REVIEW_SCHEMA })
    const findings = review ? review.findings : []
    if (findings.length) {
      feedback =
        'The gate passed, but an independent review found:\n' +
        findings.map(f => `- [rule ${f.rule}] ${f.file}${f.line ? ':' + f.line : ''}: ${f.problem}`).join('\n') +
        '\nFix each one, or if a finding is wrong say so in your summary and leave that code alone.'
      log(`unit ${id}: review found ${findings.length} problem(s) (round ${round + 1})`)
      continue
    }
    outcome = { id, outcome: 'passed', summary: impl.summary, noticed: impl.noticed || [] }
  }
  if (!outcome) outcome = { id, outcome: 'blocked', reason: `still failing after 3 rounds. Last feedback:\n${feedback}` }

  if (outcome.outcome === 'passed') {
    const c = await agent(commitPrompt(id, outcome.summary), {
      label: `commit:${id}`,
      phase: 'Commit',
      schema: COMMIT_SCHEMA,
      effort: 'low',
    })
    outcome.commit = c ? `${c.sha} ${c.subject}` : '(commit agent did not return: changes are still in the working tree)'
    results.push(outcome)
    log(`unit ${id}: ${outcome.commit}`)
    if (!c) break
  } else {
    const c = await agent(blockPrompt(id, outcome.reason), {
      label: `block:${id}`,
      phase: 'Commit',
      schema: COMMIT_SCHEMA,
      effort: 'low',
    })
    outcome.commit = c ? `${c.sha} ${c.subject}` : '(not recorded)'
    results.push(outcome)
    log(`unit ${id}: BLOCKED, stopping. ${outcome.reason}`)
    break // later units assume earlier ones are done
  }
}

const done = results.filter(r => r.outcome === 'passed').map(r => r.id)
const notRun = units.filter(u => !results.find(r => r.id === u))
if (notRun.length) log(`not run: ${notRun.join(', ')}`)
return { done, notRun, results }
