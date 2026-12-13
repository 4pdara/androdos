# Research tools (archived)

Probes written on 6-7 December 2026, before the large design decisions. They
lived on the research branches `ccr-c55602af-jrd5ji-research-a6`,
`-research-bionic` and `-research-fsbase`. They were copied here unchanged
before those branches were deleted, so that no code is lost. Their
conclusions are already implemented and documented.

| Folder | What it probes | Where the findings are |
|---|---|---|
| `a6/` | Compiled ART code and the JIT GS-prefix count on Windows x64; interpreter vs JIT bench (CI run 47721783406, evidence in `a6/results/`) | `art/windows/A6-PERFORMANCE.md`, `docs/CODEX-HANDOFF.md` |
| `bionic/` | What the original Android libc (bionic) needs from the host | `art/windows/NDK-HOST.md` (the original libc.so work superseded it) |
| `fsbase/` | Whether user mode can set the FS base on Windows x64, normal and AppContainer (CI run 47718794297) | `art/windows/NDK-HOST.md` |

Each folder keeps its original CI workflow as `workflow.yml.archived`. It is
not active: it triggered only on pushes to the deleted research branch. To
run a probe again, copy the file to `.github/workflows/` and fix its paths
(`a6` lived at `art/windows/research/a6/`; the other two already used
`tools/research/<name>/`).
