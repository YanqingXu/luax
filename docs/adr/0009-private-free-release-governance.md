# ADR-0009: Evidence-enforced promotion for private-free repositories

Status: Accepted
Date: 2026-08-24
Updated: 2026-10-22 (local Windows/WSL2 execution scope)

## Context

Luax and YanGameServer are private repositories on a GitHub plan that returns HTTP 403 for branch
protection and repository rulesets. Changing repository visibility or billing is outside the
Integration RC authorization. The former release wording required protected branches and was
therefore impossible to satisfy truthfully.

The release path still requires one reviewable chain from exact source identities through CI,
two-person authorization, signed tags and immutable assets. An evidence gate can reject an
unverified commit after a direct push, but it cannot prevent the push itself and must not be
described as branch protection.

## Decision

Luax adopts the same private-free governance model accepted by YanGameServer ADR-0028. Every RC
candidate must be a full SHA in remote `main` history. The candidate's `CI` workflow aggregates the
seven required job groups only after each group succeeds for that same SHA, uploads bounded
`required-equivalent-ci` evidence and records the observed protection state. When protection is
unavailable the evidence must contain `direct_push_prevention=false` and
`evidence-only-not-branch-protection`.

The aggregate is necessary but not sufficient for publication. Candidate and final annotated tags
must be signed; approval and independent review identities must differ; authorization may remain
valid for at most 30 days; and SBOM, checksums, provenance, exact YanGameServer integration,
performance, endurance and post-publication re-download evidence must bind the same Luax SHA.
Those publication actions remain disabled until the P3/P4 evidence exists.

A direct push invalidates prior eligibility for the new head until its own aggregate completes.
No branch name, mutable tag, local result, cached result or earlier-SHA artifact can substitute for
the aggregate. Missing, skipped, cancelled, stale or failed jobs fail closed.

## Boundaries and ownership

This decision changes CI and release governance only. It changes no Runtime, Isolate, callback,
Actor, scheduler, transport, queue, memory or ownership contract. GitHub Actions owns workflow
execution; repository administrators own main/tag writes; the protected release environment owns
time-limited authorization. Verifiers are bounded single-process file-in/file-out tools with no
runtime callbacks or re-entry.

## Consequences

- The available private-free plan can produce truthful candidate evidence without claiming a
  preventive control it does not have.
- Required-equivalent evidence does not make CI unbypassable and does not stop direct pushes.
- Tag creation, signing and publication remain P4 operations and require all downstream evidence.
- If GitHub protection later becomes available, a successor ADR may add it without rewriting the
  historical control state.

## Verification

- `tools/test_verify_required_equivalent_ci.py` covers exact job sets, same-main-push identity,
  failure/skip rejection, strict input shape and truthful protection reporting.
- `.github/workflows/ci.yml` runs the aggregate only after all seven required job groups and uploads
  `required-equivalent-ci-<sha>`.
- `tools/test_verify_documentation_consistency.py` prevents the current YanGameServer baseline and
  private-free governance wording from drifting back to the obsolete protected-main claim.
- `tools/test_verify_release_governance.py` downloads and verifies the raw aggregate artifact ZIP,
  binds its GitHub API size/SHA-256 and exact-main successful CI run, and normalizes either
  candidate-only evidence or a two-person authorization valid for no more than 30 days.
- `tools/test_verify_release_governance.py` rejects wrong ancestry, missing/failed jobs, archive
  ambiguity, digest mismatch, stale authorization, same-person review and incomplete compensation.
