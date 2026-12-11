# Cloud pass: a cached cloud cover map for shaded light

Branch `feature/cloud-pass`. Integrated in batch 15 (7 Dec 2026). Card: `.agents/tasks/pm/cards/cloud-pass.md`. This page is the design doc. The reference for the settings sits in [shaded_light.md](shaded_light.md) section 2.7a, and the wider render numbers in section 6.

## 1. What it is, and how to turn it on

Under shaded light, a cloud shadow is worked out for every lit pixel and every cloud, on each relight. In a day scene that was most of the frame. The cloud pass works the cover out once per cloud step on a coarse grid and lets the light pass read it with bilinear interpolation.

It is off by default. It needs shaded light on.

| Setting | Default | What it does |
|---|---|---|
| `config/video/shaded_light/weather/cloud_map` | `off` | `off` is the per-pixel path, unchanged. `coarse` uses the cover map. |
| `config/video/shaded_light/weather/cloud_cell` | `4` | Grid spacing in world pixels, 1 to 32. |
| `EXULT_SHADED_CLOUD_CELL` (environment) | not set | Overrides the config. 0 is the per-pixel cover. |
| `EXULT_SHADED_CLOUD_STEP` (environment) | `500` | Milliseconds between moves of the cloud shadows. `250` restores the older step. |

There is no Options row yet. The exultmsg block 0x1150-0x115F was reserved for it and not used. Set the keys in `exult.cfg` or use the environment variables. The step is an environment variable only, not a config key.

## 2. How it works

- `Shaded_cloud_map` (`shadedweather.h`) holds a rectangle in world pixels, the cell size and a grid of cover values. `sample()` wraps in whole world widths, interpolates bilinearly, and returns -1 outside the rectangle.
- `Shaded_cpu::build_cloud_map` (`shadedweather.cc`) fills the grid from the weather set. It takes explicit inputs and returns its output, with no SDL and no game state. That follows engineering rule 12: it can be split over cores or moved to a GPU compute pass later without a rewrite.
- `light_pass` builds the map on the main thread through `prepare_cloud_map`, before the workers start. The workers only read it. A position outside the map (a lifted pixel past the margin) falls back to the per-pixel cover, so a missed rebuild costs time and never gives wrong output.
- The map covers the game area plus 128 world pixels each side. It is rebuilt only when the cloud hash (position, frame, count), the blur or the cell changes, or when the view comes within 64 pixels of the edge. With no cloud on screen it is not built.
- `Shaded_cloud_cover` keeps the per-pixel code as `Shaded_cloud_cover_pixels`. With the map off, the only addition is a null check.

### Why it was designed this way

- The cloud masks are blurred over `cloud_softness` pixels, so the cover changes slowly. A coarse grid loses almost nothing, and a cell of 1 reproduces the exact cover. That gave a clear acceptance test: cell 1 must be byte-identical to the per-pixel path.
- The map is an option and off by default, because James judges the softening by eye (card, working answers 5 Dec).
- Part 2 of the card, an ambient-only relight when only the clouds moved, was skipped on 5 Dec. The map alone was the cheaper change.
- Cloud step 500 ms is the default since 6 Dec, because 250 ms missed the idle-CPU limit with or without the map (section 5).

## 3. Data formats and config keys

No data file, no registry ids in use, no key actions, no intrinsics, no save files.

- Config keys: `weather/cloud_map` (enum `off`, `coarse`) and `weather/cloud_cell` (integer), both in `data/mui_config_keys.txt` (wiring commit `b70613dfb`).
- Debug environment (see shaded_light.md): `EXULT_SHADED_CLOUD_CELL`, `EXULT_SHADED_CLOUD_STEP`, `EXULT_SHADED_CLOUD_COMPARE_DUMP=dir` (grey images of the levels without the map, with it, and the difference), and `EXULT_SHADED_VERIFY` (lights each checked paint again without the map; `SHADED-TIMING` then ends with `cloud_cmp_px`, `cloud_cmp_max_level` and the cover error).
- Self-test: `EXULT_SHADED_WEATHER_TEST=1` runs six map checks (cell 1 identical at 1000 random points, wrap, cell 4 error, outside, world edge, no clouds). The weather self-test total was 46 passed, 0 failed (batch 15 results, c1 row; the review).

Stock unchanged: shaded light off is the stock palette path. With `cloud_map=off` the path is the old one by construction (review, `.agents/tasks/cloud-pass/review.md`). Cell 1 gave 0 differing pixels over 262 verified paints (card, Result).

## 4. Accuracy

From the card (5 Dec) and the difference page `.agents/tasks/cloud-pass/report.html`:

| Cell | Max cover error | Max level difference |
|---|---|---|
| 4 | 0.15 | 1 |
| 8 | 0.19 | 1 |
| 16 | 0.43 | 3 |

shaded_light.md 2.7a quotes 0.16 worst case and mean 0.0001 for cell 4, and the batch 15 self-test sample gave max 0.071 and mean 0.002. These come from different samples. All agree on a maximum of one light level at cell 4.

## 5. Timings against the budgets

Source: `.agents/tasks/integration/batch15/batch-results.md`, "Quiet-machine re-measure". Binary at `f4a52da67`; the later head only reformats and rewrites one lambda. `bench.lock` held, no other build or test running, `verify_paints` 0, `EXULT_SHADED_*` cleared except the row's own. The Mac was not idle at rest (load 4 to 6 from WindowServer and security agents). Default threads is 8 workers. Per-pixel is the shipped default and coarse is cell 4.

**Render frame budget, shown frames, p50 / p95 ms.** Limits: 960x600 and 1146x480 p50 <= 8, p95 <= 25, 1-thread p95 <= 50. 1720x720 p50 <= 16, p95 <= 40, 1 thread report only.

| Size | Scene | Per-pixel | Coarse | Per-pixel, 1 thread | Coarse, 1 thread |
|---|---|---|---|---|---|
| 960x600 | night-still | 9.4 / 24.4 | 8.1 / 24.2 | 21.4 / 45.5 | 8.5 / 45.0 |
| 960x600 | night-walk | 8.6 / 23.6 | 8.9 / 23.9 | 8.4 / 45.4 | 7.3 / 43.1 |
| 960x600 | day-street | 8.3 / 21.8 | 8.6 / 23.1 | 38.6 / 44.0 | 12.9 / 35.7 |
| 960x600 | fight | 6.8 / 21.2 | 6.7 / 19.8 | 18.3 / 42.1 | 6.6 / 34.3 |
| 1146x480 | night-still | 9.5 / 23.1 | 9.7 / 25.1 | 12.8 / 42.3 | 9.6 / 42.6 |
| 1146x480 | night-walk | 9.6 / 23.9 | 9.6 / 24.4 | 8.9 / 44.8 | 7.6 / 37.2 |
| 1146x480 | day-street | 9.2 / 22.9 | 10.0 / 22.4 | 16.2 / 37.2 | 15.3 / 34.3 |
| 1146x480 | fight | 7.6 / 19.7 | 7.6 / 18.6 | 14.8 / 37.8 | 11.2 / 32.0 |
| 1720x720 | night-still | 16.2 / 35.5 | 15.1 / 37.2 | 15.0 / 72.5 | 15.5 / 69.5 |
| 1720x720 | night-walk | 16.0 / 37.9 | 14.2 / 37.1 | 16.1 / 72.4 | 15.9 / 71.4 |
| 1720x720 | day-street | 27.4 / 29.7 | 24.3 / 27.7 | 81.5 / 87.1 | 59.2 / 64.5 |
| 1720x720 | fight | 26.5 / 29.9 | 23.9 / 28.4 | 83.0 / 97.0 | 59.5 / 62.8 |

How it stands:

- p95 passes at default threads everywhere except 1146x480 night-still coarse (25.1 against 25). Every 1-thread p95 at 960x600 and 1146x480 is under 50.
- p50 misses the 8 ms limit in 6 of the 8 scene and size pairs at 960x600 and 1146x480 (8.1 to 10.0 ms). The night scenes have no cloud shadow and miss by the same amount, so the clouds are not the cause.
- 1720x720 day-street and fight miss p50 (24 to 27 ms against 16). The no-cloud floor measured on 5 Dec was 23.4 and 19.3 ms (card), so most of that miss is the lit frame, not the clouds.
- The map matters most at 1 thread: day-street 38.6 to 12.9 ms at 960x600, and 81.5 to 59.2 ms at 1720x720. At default threads it saves 0 to 3 ms, because 8 workers share the clouds. The review estimates the map takes the clouds from about 5 ms to about 1.5 ms per paint (a 5 Dec figure from a loaded machine).

**Idle CPU with a Clouds effect, night-still, 1146x480, percent of one core, seconds 8 to 18.** Limit: stock + 20 points.

| Config | Mean | Over stock |
|---|---|---|
| stock (shaded light off) | 18.5 | |
| per-pixel, 250 ms | 41.1 | +22.6 (over) |
| coarse, 250 ms | 39.4 | +20.9 (over) |
| per-pixel, 500 ms | 36.6 | +18.1 |
| coarse, 500 ms | 35.0 | +16.5 |

The 500 ms step is what brings idle CPU under the limit. The map alone does not.

### Waivers (James, 6 Dec)

- p50 8.1 to 10.0 ms against 8 at 960x600 and 1146x480, and 24 to 27 ms against 16 at 1720x720 day-street and fight. Waived. The cost is shaded light itself, already installed since batch 11, not this feature, which is off by default. The shaded-light speed pass is the fix.
- p95 at 960x600 night-walk at default threads (27 to 31 ms against 25) and 960x600 night-still per-pixel at 1 thread (50 to 58 ms against 50). Waived. Both are a regression between the two measuring rounds, with mod content merged on 6 Dec as the probable cause. A bisect of mod main on a quiet machine was to follow. Batch 15 found the 500 ms default is not the cause: the same rows at 250 ms gave 31.5 and 29.7 (night-walk) and 53.2 and 52.6 (night-still).
- Not measured: the UI budget (this feature draws no UI), a real window, real audio and a GPU path. All timings are from one Mac.

Tier (c) at batch 15 (batch-results.md rows c1 to c4): ASan+UBSan on the scenarios, including the coarse map at cell 4 with 8 workers on night-still and day-street, zero reports. `leaks --atExit`, no new kind of root. TSan was not run, because the map is built on the main thread and only read by the existing workers. clang-tidy failed rule 11 for the batch (49 new warning keys, mostly in void fill) and was recorded as non-blocking. CI green on all five jobs for the batch head; the branch head `8a6366a1c` has four green jobs, and ci-macos had no hosted runner on the first attempt.

## 6. Known problems and limits

- **Off by default.** Nothing turns the map on for a player. There is no Options row, so a tester needs `exult.cfg`.
- **Default threads gain little.** On an 8-worker machine the map saves 0 to 3 ms. It is mainly a 1-thread and low-core fix.
- **The 1720x720 day scenes still miss the budget** (waived). The clouds were a small part of the miss.
- **Cloud shadows move in steps.** The Clouds effect moves its clouds every 100 ms. The shadows follow every 500 ms, so they hop up to 12 px at the fastest cloud speed. The blur is 6 px. James checks the motion in game, and he can restore 250 ms with `EXULT_SHADED_CLOUD_STEP=250`, at the cost of +20.9 to +22.6 idle points.
- **Every cloud step still relights the whole game area.** The map speeds the cover work and does not reduce the number of relights.
- **Cell 16 is visibly coarse** (max level difference 3). The config accepts 1 to 32.
- **The wording in shaded_light.md** sections 6 and 7 dates from before the map: "None is built" for the cached cloud map and the 40 to 44 ms day-street figures are the earlier, loaded-machine numbers. This page has the later ones.

## 7. What's next

- An Options row in the lighting group, with the exultmsg block 0x1150-0x115F. Not started.
- James decides whether `coarse` becomes the default. Per the card he decides on the difference page, and he asked for a quiet-machine re-measure first. That is now done (section 5). Nothing was changed.
- Ambient-only relight (card part 2). Built only if the budget is still missed after the speed pass.
- A GPU compute port of `build_cloud_map`, alongside the GPU lighting work (#1066).
- The shaded-light speed pass for the lit frame at 1720x720.

## 8. Credits

Written for the SIR Edition. It plugs into shaded light; see [shaded_light.md](shaded_light.md) section 9 for that feature's credits.
