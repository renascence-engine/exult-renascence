# Continuous integration for the SIR Edition

Every push to `feature/*` and `fix/*` in `renascence-engine/exult-renascence` runs the workflows in `.github/workflows/`.

## What runs

| Workflow | Runner | What it does |
|---|---|---|
| `ci-linux` | ubuntu-latest | autoreconf, configure, `make` (gcc and clang), then `make check` |
| `ci-macos` | macos-latest | autoreconf, configure, `make`, then `make check` |
| `ci-windows` | windows-2022 and windows-11-arm | MSYS2 MinGW builds (UCRT64, clang64, clangarm64) via `Makefile.mingw`, plus the installers |
| `ci-msvc` | windows-2022 | Visual Studio build of Exult and Exult Studio |
| `format-check` | ubuntu-latest | clang-format 19 against the upstream `.clang-format` (132 columns, tabs). Blocking on `feature/*`, `fix/*` pushes and on pull requests, but only for lines changed against upstream `master` (the base tree has existing violations in about 20 files, which upstream treats as informational) |

Superseded runs on the same branch are cancelled (`concurrency`), to save minutes.

## What does not run

Upstream-only jobs are gated with `github.repository_owner == 'exult'`, so they are skipped in our repository: `ci-android`, `ci-ios`, `ci-freebsd`, `ci-omnios`, `codeql`, the nightly `snapshots*`, `released` (VirusTotal) and `coverity-scan` (already gated upstream). `notify` is already gated upstream. On upstream's own repository nothing changes.

`ci-msvc` was gated to upstream owners only; `si-restoration` and `renascence-engine` are added to that list.

## Enabled workflows in renascence-engine/exult-renascence

The repository had every workflow except "SIR Edition release" disabled. On James's OK (29 Nov) these five were enabled with `gh workflow enable <name> -R renascence-engine/exult-renascence`: `ci-linux`, `ci-macos`, `ci-windows`, `ci-msvc`, `Format check`. The others stay disabled. To switch one off again: `gh workflow disable <name> -R renascence-engine/exult-renascence`.

Pushes that only change docs or workflow files other than the CI file itself do not start `ci-linux`, `ci-macos` or `ci-windows` (path filters). Use `gh workflow run <name> -R renascence-engine/exult-renascence --ref <branch>` to start one by hand.

## Tests

- `make check` runs on Linux and macOS. This base has no automake test programs yet; the only thing it runs is `tools/mockup`'s `check-local`, which needs an SDL video driver (`SDL_VIDEODRIVER=dummy` on Linux, because the runner has no display). A feature branch that adds tests under `TESTS` gets them run automatically.
- `Makefile.mingw` has no `check` target, so the Windows jobs only build.
- The headless scenarios (`run-headless`, the mui `run.sh`) need the Serpent Isle game data, which cannot be in a public repository. They run locally only, using `tools/sir/check-feature.sh` once it exists. CI is the source of truth for "builds on all three" and for formatting, not for headless behaviour.

## Windows failure on `sir-v0.9.0-beta.1`

The run on 17 Nov 2026 (observed on that tag's sources; this base's `misc_buttons.cc` does not include `exult_flx.h`, but the step is harmless and correct) failed on all three MSYS2 jobs for two reasons:

1. `pkg-config: command not found`. The workflow did not install `pkgconf`, so the SDL3 flags were empty. Upstream added `pkgconf` (and `make`) to the package list afterwards; this base already has it.
2. `gumps/misc_buttons.cc: fatal error: 'exult_flx.h' file not found`. `gumps/misc_buttons.o` includes the generated `data/exult_flx.h` but has no make dependency on it in `Makefile.common`, so with `make -j 5` the object can be compiled before expack has generated the header. The workflow now has a "Generate flex headers" step that builds `data/exult_flx.h`, `data/exult_bg_flx.h` and `data/exult_si_flx.h` first.

The cleaner fix is to add the missing dependency in `Makefile.common` (an engine change, so left for its own PR).

## Not verified locally

The workflows were checked with `actionlint` and a YAML parse. They have not run on GitHub yet; the first push of a `fix/*` branch to `renascence-engine/exult-renascence` is the real test.
