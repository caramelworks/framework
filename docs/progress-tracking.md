# Progress inventory

Run `./scripts/progress.sh` from the framework repository (Python 3, no network).
It calculates overall and per-component percentages directly from
`docs/progress.json`: sum of completed feature weights / sum of all weights.
Feature counts are shown separately; pending, in_progress and blocked carry no
completion credit. This is **estimated**, not a claim of exhaustive parity.

The initial inventory represents all 38 directories in the pinned
`src/Illuminate`, plus Caramel delivery infrastructure. Features have complexity
weights from 1 to 5. Continue splitting broad items as source/tests are audited;
retain unfinished scope and explain weight changes in the progress ledger.
No ecosystem package ports are counted. Native equivalents of PHP runtime
features require an explicit behavioral decision, not silent removal.

For every implementation commit, update the relevant status/evidence, current
and next tasks, UTC timestamp and test results. A feature earns completion only
with code, tests, necessary docs and a commit containing those artifacts.
Write JSON to a sibling temporary file and atomically rename it into place.
The viewer never writes files; it rejects invalid statuses/weights, duplicate IDs
and completion without evidence. The test verifies weighting and invalid data.
