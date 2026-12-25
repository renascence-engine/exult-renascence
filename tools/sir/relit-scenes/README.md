# Relit harness: scenes, runner, comparator (Phase 0)

Spec: `.agents/tasks/relit/full-analysis.md` section 6.3 and phase 1 in 6.2. Hidden mode: `.agents/tasks/relit/phase0/hidden-mode.md`. Capture shim: `../relit-ref/README.md` (needed in the build under test).

| File | Role |
|---|---|
| `scenes.tsv` | The 14 phase 1 scenes: name, tile x y z, times, description. |
| `scripts/<scene>.script` | One dev-script text per scene (`#` comments, one command per line). Placeholders: `@HOUR@ @MIN@ @DUMP@ @SKIP@`. The reference build and our build read the same text. |
| `run-scenes.ps1` | Runner, on the PC. One process per scene x time x resolution, hidden, through `run-hidden.ps1 -Direct`. Writes `<Out>\<scene>__<HHMM>__<W>x<H>\dump\` and `summary.tsv`. |
| `relit_compare.py` | Three-layer comparator (standard library only; the PC's MSYS2 Python has no numpy). |
| `thresholds.json` | Phase 1 thresholds: spec limits, masked uniform fields, and the measured reference-against-reference noise (only the non-zero entries). Made on 14 Dec from 3 reference runs of every phase 1 run. |
| `golden-phase1.tsv` | The phase 1 golden set's hashes: every file of every run's dump (168 runs), with the reference binary's SHA-256. The files themselves stay on the PC, `C:\sir\relit-ref\golden\phase1\<run>\dump\`. |
| `golden-phase1-noterrain.tsv` | The phase 1 port's reference (14 Dec, Kiro decision A): the same reference exe, captured with `-Video hd_terrain=0,hd_seasons=no`, because phase 1 has no terrain raise (phase 6) and no Climate seasons (a later phase). Files on the PC in `C:\sir\relit-ref\golden\phase1-noterrain\<run>\dump\`, which also holds 56 runs outside the plan's 168 (every time for the trinsic and fight scenes). The climate phase must re-check against `golden-phase1.tsv`. |
| `thresholds.example.json` | The layout of a thresholds file, with a made-up noise entry. |
| `test_relit_compare.py` | Synthetic tests (`python3 test_relit_compare.py`). |
| `run-hidden.ps1`, `check-hidden-br.ps1`, `hidden-probe.c` | Hidden-window launcher and checks from the earlier step. |

## Run a scene (on the PC, over `tools/pc/sir-pc`, after the branch is pushed and pulled)
```
powershell -NoProfile -ExecutionPolicy Bypass -File <repo>\tools\sir\relit-scenes\run-scenes.ps1 ^
  -Exe C:\sir\relit-ref\br-shim\Exult.exe -Out C:\sir\relit-ref\runs\ref1 ^
  -Scenes trinsic-night-still -Times 23:00 -Res 960x600
```
- `-Scenes all` or a comma list. `-Times default` uses the scene's own list, `all` gives 06:00, 12:00, 18:30, 23:00. `-Res 960x600,1146x480,1920x1080,2560x1440`.
- `-SkipPass 3` (default) leaves water and air out, as phase 1 requires. `-Repeat 3` makes `-r1..-r3` folders for the noise floor. `-ListOnly` prints the run names. `-Force` refills one existing run folder (exact path only).
- Exit 90 from `run-hidden.ps1` (a visible window) counts as a failed run. The runner sets `SDL_VIDEODRIVER=windows`, `SDL_GPU_DRIVER=vulkan`, `EXULT_HIDDEN_WINDOW=1`, `EXULT_SHIM_STILL=1`, `EXULT_SHIM_STEP_MS=16` (the game clock moves 16 ms a main-loop pass, see `../relit-ref/README.md`) and clears `EXULT_SHADED_*`. It starts the game with `--nomenu` and puts `C:\msys64\clang64\bin` on `PATH` for the runtime DLLs. `-TimeoutSec` kills a run that hangs (exit 91).
- Each run uses a fresh empty gamedat and saves (a new game plus god mode plus teleport), never James's saves or config.

## Compare
```
python3 relit_compare.py --ref C:\sir\relit-ref\golden\phase1-noterrain --test <runs\ours1> --thresholds thresholds.json --out relit-parity-1.md --phase 1
python3 relit_compare.py --ref <runs\ref-r1> --test <runs\ref-r2> --write-noise thresholds.json    # noise floor, R against R
```
Runs are matched by folder name. Exit 0 all pass, 1 any fail, 2 bad input. The Markdown table gives PASS/FAIL for L1, L2 and L3 per run, the first failing layer, the worst item, then a table of every failing item with measured value and threshold. A run fails if any layer fails, so a frame that passes L3 but fails L1 or L2 is a failure.

| Layer | Items | Metric (limit) |
|---|---|---|
| L1 | index, planes, layers, palettes, roof, terrain, leaf, print and river maps | `diff_bytes` (0) |
| L1 | `uniform_block0..3`, float32 | `uniform_rel` (1e-6); block 0 float 2 (`tex_size[2]`, the clock) masked, more via `uniform_mask` |
| L2 | RGBA8 pass targets | `outside2`, share of texels with any channel more than 2 levels off (0.001); `max_err` (8) |
| L2 | half-float targets (`shore`, `glow`, `bloom*`, `lit`, `wet`, `air`) | `float_rel` (1e-3), denominator floor `float_floor` 1e-4 |
| L3 | `final.png` | `mae` (0.5); `outside4` (0.01); `ssim_deficit` = 1 - SSIM (0.01) |

Threshold per run, item and metric = max(limit, 3 x the noise-floor value for that run and item). `noise` in the thresholds file is keyed by run folder name, with `"*"` as a fallback for every run.

Notes:
- SSIM is the mean over non-overlapping 8 x 8 luma blocks (standard constants), not a Gaussian-window SSIM. It is cheaper in pure Python and is applied the same way to every run.
- An item present in only one run is a failure. An item absent from both (for example `wet` and `air` under `skippass 3`) is skipped.
- `final.png` is read by a built-in decoder (8-bit, non-interlaced), which covers what `dump` writes. Equal hashes skip the pixel work.
- Pure-Python compare of a 960x600 run takes a few seconds; 2560x1440 takes longer.

## Known weak spots
- **Actor mask** (`actor_mask` in `thresholds.json`, Kiro 15 Dec). For runs whose name contains `trinsic-night-walk__`, every walker (uniform block 2, floats 192-383) present in only one of the two runs is masked: a box from its foot point up and left by its sprite height plus its radius, with an 8-pixel margin, in every L1 image and L2 target of the index plane's size, along with the walker uniforms and their count (block 0 float 62). Walkers present in both runs (the party, which steps identically) are compared as usual. L3 is masked too, with the L2 boxes (`actor_mask.l3`, Kiro decision 15 Dec, night-walk only). Reason: in our base the town NPCs step at other times than in the reference fork, because the game logic and the rand() order differ; this is not a lighting difference. Shadows cast outside the box, the roof and leaf maps, and lights are not masked, so a difference there still fails. The report lists each masked run with its actor and pixel counts.
- `trinsic-night-walk` walks before freezing. With the game clock (`EXULT_SHIM_STEP_MS`) it is the same every run; after its 4 s of waits the Avatar has arrived, so it is not caught mid-stride.
- Intermittent (14 Dec noise floor, `.agents/tasks/relit/phase0/noise-floor.md`): `britain-bakery` 18:30 2560x1440 records two ships' wake points in 2 of 9 runs (masked for phase 1: uniform block 0 floats 632-635, `wake_info`, and block 2 floats 560-943, `wakes[]`); `cave-day` 18:30 2560x1440 has one different `shore` texel in 1 of 9 runs, which raises that run's `shore` limit to 3 x 0.27. A run that fails only there should be run again before it counts.
- One run (britain-bakery 12:00 2560x1440, before the fixes) hung once in the 1500 ms wait and was killed by the timeout; its re-run was fine.
- `trinsic-house` relies on the engine hiding the roof when the Avatar stands inside; the log carries a `roofmap`.
- Weather, water and ship scenes belong to later phases and have no scripts yet.
## Serpent Isle scenes and the data-matched parity (relit-si-rows)
- `scenes-si.tsv` holds all 24 of Britannia Relit's `places_si` (11 from M3 plus 13 added: fawn-north, seminarium, mad-mage-isle, shamino-castle, bull-tower, goblin-village, gwani-village, draygan-camp, start-ship z=1, icebergs, icy-sea, moonshade-meadow, dream-world), four interiors (`si-fawn-house`, `si-monitor-house`, `si-moonshade-house`, `si-sleeping-bull-inn`, Avatar inside, `house` variant) and `si-fawn-782` (stills only).
- `capture-si-data.sh <exe> <outroot> <tag> <patchdir>` captures SI phase 1, 2 and 4 with a patch folder that holds our `hd_lights.txt` and `shape_info.txt`, for both the reference (br022-shim) and ours, so the comparison is renderer against renderer on identical data. `compare-si-rows.sh` compares them. The vanilla goldens stay as proof that the delta is the named data rows (782, 998, 926, 992 and the `@overlay` rows).
- `bench_present.py <ref-r1> <ref-r2> -- <ours-r1> <ours-r2> [mode]` makes the presented-frame interval table (the rule 9b metric since 24 Dec) from `bench-5080.sh` track files: p50, p95 and max of the gaps between presents, frames 121-720, nothing dropped. `bench_pairs.py` stays for the old corrected work time.
