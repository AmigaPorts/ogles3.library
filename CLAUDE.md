# ogles3: notes for Claude

OpenGL ES 3.1, with OpenGL ES 3.2 features as extensions, for AmigaOS 3 on the PiStorm's
V3D 4.2 GPU (Raspberry Pi 4, Emu68). Grown from ogles2.library 1.x (its own repository).

**Read first:** [`CONTRIBUTING.md`](CONTRIBUTING.md) (the handbook: build machine, building,
testing on the Amiga, conventions, traps) and [`docs/DEVELOPMENT_PLAN.md`](docs/DEVELOPMENT_PLAN.md)
§13 (status; its "Next" list is the work queue). This repository's work is OpenGL ES 3, on branch `main` (`es32` until
2026-12-27; `gles3` is the old 1.0 branch, no work goes there):
[`docs/GLES3_PLAN.md`](docs/GLES3_PLAN.md), "Hand-off of 2026-10-29" at its top, first (performance work, `tools/perf/`; then §1's "Hand-off of 2026-10-27"); this copy's
builds go to `~/ogles3-build` (`. ./local.env`, not in git).

## Build machine

Ubuntu 24.04, on Windows inside WSL; everything builds there, the repository may live on a
Windows drive (`/mnt/c/...`), output goes to `~/ogles3-build` (`local.env`); the release archive is built
by `bash release/build_release.sh` (CONTRIBUTING.md, "Building"; `sdl` adds the SDL archive); `... dist` also refreshes the
committed archives in `release/dist/` (only when a release changes: ~10 MB of history each). Set it up with the scripts in
[`dev/host-setup/`](dev/host-setup/README.md) in the order its README gives (the toolchains
take hours). Ports fetch their own sources at pinned commits on first build (gl4es, SDL2/3,
Quake III: `ports/ioq3/sources.sh`). The GitHub repositories are public; pushing from WSL
needs credentials (CONTRIBUTING.md, "Access").

## Rules

- When something is done, decided or found, update the plan (the relevant section and §13)
  in the same change; do not write separate documents.
- Commit only when asked; the commit message ends with the agent attribution line.
- Never commit `tools/amictl/station.local` (the test station's token) or screenshots.
- From 2026-11-16 the A1200's runs go through amigent instead of amictl (the fork
  `ladislawv/amigent`, `C:\- CPP\amigent`, port 6502, `amigent-ctl`; ogles2pi3's
  CONTRIBUTING.md "The Pi 3 card and the amigent station" and `tests/a1200/p5_run.sh`
  are the model; ogles3's runner: `bash tests/a1200/a_run.sh <package>...`, Git Bash,
  `LIBS_INSTALL=1` to put the package's library and compiler into `LIBS:` first).
  Never commit the amigent key (`~/.config/amigent/key-*`).
- Tests on the A1200 ran through `tools/amictl` (`runpkg` a package from
  `tests/a1200/<name>`); it is the `ladislawv/amictl` repository as a git submodule:
  improvements to amictl are made there (its own clone or the submodule's checkout),
  committed and pushed there, then the submodule moved here; visible tests show each state about a second; benchmarks run short.
- Before rebooting the Amiga or changing its system files, ask the user.
- Do not modify sources outside this repository (the Quake III trees are clones made by
  `ports/ioq3/sources.sh`; changes to them are patches in `ports/ioq3*/patches/`).

## Traps that cost time (more in CONTRIBUTING.md)

- PowerShell mangles `$`, `\` and quotes passed to `wsl bash -c`: write a script file and
  run `wsl -d Ubuntu-24.04 bash <script>` (the name `wsl -l` lists; on some machines `Ubuntu`).
- Windows Python writes CRLF; files here are LF (`.gitattributes`). Make patches to the
  ported sources against the clones the builds use (`~/ioq3-upstream`, `~/ioq3-amiga-ogles3`, in
  WSL), not against a Windows checkout: git on Windows turns LF into CRLF there.
- An ogles3.library (or ogles2.library) already in memory stays there: test scripts
  run `Avail FLUSH` first.
- An ogles3 installed in the Amiga's `LIBS:` (by the release's `Install-ogles3`) wins over a
  package's `libs/` (added after it), unless the program's own drawer has a newer version
  (`OGLES3Open` since 2026-12-08; at the same version the installed one): check `List LIBS:ogles3#? LIBS:v3dglslc3` before tests.
  The station cannot answer the installer's questions: `Execute Install-ogles3 ALL`.
- The library is `ogles3.library` 1.3, release 1.1 (docs/GLES3_PLAN.md, "Release 1.1"): its compiler `v3dglslc3`, cache `OGLES3Cache:`, log `T:ogles3.log`, settings
  `ENV:OGLES3/`; the test packages keep their `ogles2-` names.
- Quake III keeps settings in `home/baseq3/q3config.cfg` between runs: delete it for a clean
  comparison. A timedemo's sound is garbled by nature (it runs faster than real time).
