# docs/archive — superseded hand-offs and executed plans

Moved here on 2026-12-19 so that `docs/` holds only the live references. Nothing in this
folder is current: each file was true on the day it was written, and a later part
replaced it. They are kept because the code, `gotchas.md`, `phase*-notes.md`,
`port-history.md` and `open-items.md` cite them hundreds of times, and a retraction or a
dead end recorded in one of them still stops someone re-deriving it.

What is here:

- `partNN-kickoff.md` (parts 29-118) — the per-session hand-offs. Each superseded the one
  before it. The last hand-off of the original project is `docs/final-state.md`, not any
  of these.
- `d3d-kickoff.md`, `d3d-phase-c*-kickoff.md` — the per-part hand-offs of the D3D
  translation build-out. `docs/d3d-translation-plan.md` is the plan and stays live.
- `coop-part*-kickoff.md` — the co-op hand-offs. `docs/coop-plan.md` is the whole record.
- `perf-plan-part47..118.md`, `perf-plan-{autonomous,overnight}.md`, `perf-cpu-plan.md`,
  `perf-state-parked.md`, `perf-nightrun1.md` — executed or superseded performance plans.
  The live performance to-do is `docs/perf-plan-part122.md` §7 (upstream) and
  `docs/perf-plan-macos-cz-draw.md` (the fork's macOS work).
- `phase{1,3,5}-kickoff.md`, `phase-av-kickoff.md`, `runtime-plan.md`, `phase5-3d-plan.md`,
  `phase-av-plan.md` — the bring-up phase plans and hand-offs. The findings live in
  `docs/phase{1,3,5}-notes.md` and `docs/phase-av-notes.md`.
- One-off plans that were executed: `part60-night-plan.md`, `part69-night-plan.md`,
  `part72-fix-plan.md`, `part99-amd-hang.md`, `part101..103-*.md`,
  `picture-plan-part109.md`, `lighting-plan-part119.md`, `async-pipeline-plan.md`,
  `msaa-plan.md`, `native-kbm-plan.md`, `native-kbm-phaseA.md`,
  `kbm-struggle-prompt-plan.md`, `localization-and-bootskip-plan.md`,
  `mouse-camera-uncap.md`, `rt-and-fov-plan.md`, `release-github-plan.md`,
  `xenia-capture-requests-round2.md`.
- `release-notes-next.md` — the draft collected after v1.1.2; it was folded into
  `docs/release-notes-v1.1.3.md`.

**Citations.** Full paths (`docs/<name>.md`) in the code and the docs were
rewritten to `docs/archive/...` when the files moved. Older docs also cite these files
by bare name (`part82-kickoff.md`); those were left as written, and every such name
resolves in this folder. Links between archived files still use their old relative names.

**Paths that were already missing.** 16 `docs/*.md` paths cited in the code and the docs
did not exist before this cleanup either (at `23de27e`): files the original project never
committed or later renamed, and one (`docs/runtime-plan.md` inside an Asura's Wrath path)
that is a path in another repository. The archive did not add any.
