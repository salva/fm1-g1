---
name: iterative-engineering
description: Use for complex engineering changes when the user explicitly authorizes independent subagents to compare architectures, challenge designs and plans, implement in parallel, benchmark real workloads, and review fixes.
---

# Iterative engineering

The coordinator owns scope, decisions, integration, and evidence. Confirm explicit user authorization before delegating. If independent agents are unavailable, report the limitation; self-review cannot satisfy an independent gate. Respect the requested endpoint (e.g. stop after a reviewed plan for planning-only work).

## Bound the work

Record the goal, exclusions, observable invariants, acceptance thresholds, available resources, and stopping budget. Pin the reference revision, fixtures, and environment. Capture current results before edits; distinguish existing failures from regressions. Keep reference outputs immutable and investigate disagreements with the specification.

Give independent agents the same facts and constraints. Collect first passes before sharing peer conclusions. Keep analysis and review read-only. Track each finding as `severity | evidence | impact | owner | resolution | recheck`.

## Decision and delivery gates

1. **Analyze independently.** In parallel, ask at least two agents to trace behavior from inputs to outputs, identify dependencies and failure modes, and test assumptions against code, traces, or measurements. Reproduce disputed claims before proceeding.
2. **Compare designs.** Give independent designers the reconciled facts. Request distinct alternatives, including a clean-sheet design and an incremental option. Compare correctness, complexity, performance, operability, and transition cost against the reference. Choose the strongest architecture for the requirements. Treat migration cost as a tradeoff; existing internals are not invariants.
3. **Synthesize and challenge.** Specify the chosen boundaries, contracts, data flow, failure handling, rejected options, and decisive evidence. Have a fresh reviewer try to falsify the design with concrete counterexamples. Revise and resubmit; prototype uncertain assumptions before committing to them.
4. **Plan and challenge.** Turn the design into dependency-ordered batches. Each task needs an owner, exclusive write scope, inputs, outputs, exact verification commands, expected results, and recovery step. Have an independent reviewer walk the sequence from the pinned baseline, checking prerequisites, conflicts, intermediate buildability, and acceptance coverage. Repair and re-review before implementation.
5. **Implement and integrate.** Establish shared contracts first. Dispatch ready, disjoint tasks in parallel; assign one owner to shared files. Workers return changes, checks, results, and deviations. Pause affected tasks on contract changes. Integrate in dependency order, checking interfaces and invariants after each batch. Run the project's required gates on the integrated revision.
6. **Measure.** Run reference and candidate on the same representative real workloads, hardware, inputs, build settings, and cache policy. Verify equivalent outputs first. Alternate repeated runs after warm-up; report sample counts, median, spread, units, and deltas against thresholds. Retain commands and raw results. Label noise, missing hardware, or unavailable data explicitly; estimates and synthetic tests cannot establish real gains.
7. **Review the result.** A fresh non-author checks the integrated diff, original requirements, regression coverage, and benchmark evidence. Ask them to reproduce likely failures. Route findings to owners, integrate fixes, rerun affected checks and measurements, and obtain independent re-review of fixes and interactions.

## Recursion and exit

Reapply these gates only to a separable high-risk question with a narrower scope, explicit return contract, and remaining authorization and budget. The coordinator controls delegation; children cannot expand scope. Default to one nested level and two revision rounds per gate within the overall budget.

Advance when blocking findings are resolved with evidence. Stop on exhausted budget, repeated lack of progress, or an unresolved requirement conflict. Report the blocker and smallest decision or experiment needed. Claim completion only when acceptance checks pass and independent review clears blockers. Summarize decisions, revisions, measured results, remaining risks, and reproduction commands.

## Reusable briefs

- **Assignment:** `Role | question | reference | allowed paths | invariants | deliverable | checks | budget | stop conditions`
- **Challenge:** `Find a failing input or violated contract. Cite evidence, severity, and a verification step. Return unresolved uncertainties separately.`
- **Example plan:** `A: freeze parser fixtures → B/C in parallel: decoder (src/decode/) and replay runner (bench/) against A's contract → D: integrate; run make test and make bench TRACE=data/session.log; require identical records and ≥15% lower median latency. If records differ, isolate the first mismatch before timing.`
