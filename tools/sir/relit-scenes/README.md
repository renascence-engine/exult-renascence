# Relit harness: scenes, runner, comparator (Phase 0)

Spec: `.agents/tasks/relit/full-analysis.md` section 6.3 and phase 1 in 6.2. Hidden mode: `.agents/tasks/relit/phase0/hidden-mode.md`. Capture shim: `../relit-ref/README.md` (needed in the build under test).

| File | Role |
|---|---|
| `scenes.tsv` | The 14 phase 1 scenes: name, tile x y z, times, description. |
| `scripts/<scene>.script` | One dev-script text per scene (`#` comments, one command per line). Placeholders: `@HOUR@ @MIN@ @DUMP@ @SKIP@`. The reference build and our build read the same text. |
| `run-scenes.ps1` | Runner, on the PC. One process per scene x time x resolution, hidden, through `run-hidden.ps1 -Direct`. Writes `<Out>\<scene>__<HHMM>__<W>x<H>\dump\` and `summary.tsv`. |
| `relit_compare.py` | Three-layer comparator (standard library only; the PC's MSYS2 Python has no numpy). |
| `thresholds.example.json` | Spec limits, masked uniform fields and the layout of the noise-floor data. |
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
- Exit 90 from `run-hidden.ps1` (a visible window) counts as a failed run. The runner sets `SDL_VIDEODRIVER=windows`, `SDL_GPU_DRIVER=vulkan`, `EXULT_HIDDEN_WINDOW=1`, `EXULT_SHIM_STILL=1` and clears `EXULT_SHADED_*`.
- Each run uses a fresh empty gamedat and saves (a new game plus god mode plus teleport), never James's saves or config.

## Compare
```
python3 relit_compare.py --ref <runs\ref1> --test <runs\ours1> --thresholds thresholds.json --out relit-parity-1.md --phase 1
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
- `trinsic-night-walk` takes real steps before freezing, so it depends on frame count. The noise-floor step must show it is stable, or its `walkto` wait needs changing.
- `fight` places monsters with `spawn` in a frozen time queue; untried.
- `trinsic-house` relies on the engine hiding the roof when the Avatar stands inside; the log carries a `roofmap`.
- Weather, water and ship scenes belong to later phases and have no scripts yet.
