# Relit light (Britannia Relit port, phase 1)

Edition T (shared technology). Card: `.agents/tasks/pm/cards/relit-port.md` in the project repo. Registry block: `docs/sir/registry.md` section 29.

Relit light is an opt-in lighting mode for strong GPUs. It draws the world into a G-buffer and lights it with GPU passes: shadows from walls and trees, glow, bloom, ambient occlusion, a lit night. It is a port of the renderer in Britannia Relit (`britannia-relit/britannia-relit`, commit f2fdb21, GPL-2.0-or-later). Phase 1 covers the Black Gate light only.

With the mode off, or with no `hd_lights.txt`, the game is the same as stock. Shaded light and Classic are not changed (`shadedlight.cc` and `shadedgrid.cc` are not edited).

## How it works

1. `Game_window::paint` stamps each object's flats, walls and shapes into the G-buffer beside the normal indexed frame (`relit_stamp.cc`, hooks in `gamerend.cc` and `imagewin/ibuf8.h`). The stamp rules sit next to the shaded light hooks and are mutually exclusive with them.
2. `Game_window::update_lighting` and `collect_lights` (`relit_frame.cc`, `relit_collect.cc`) gather the lights, the walkers (people as capsule shadows), the window glow sources, the sun and moon state and the palette.
3. `imagewin/relit/lightrender.cc` runs the passes on the existing SDL_GPU device (`screen_renderer` in `imagewin/imagewin.cc`): occlusion, blur, ambient occlusion, mask, glow, bloom, lighting, post. The SPIR-V headers in `imagewin/relit/shaders/` are the reference's, unchanged (only reformatted). The water, air and sea passes are copied but skipped.
4. If the device or the data is missing, the game logs `RELIT: fallback (<why>)` and uses Shaded light, then Classic.

The Metal (`.msl.h`) headers are not in the reference clone, so Relit runs on Windows with Vulkan only. On other builds the mode is forced off with `RELIT: fallback`.

## Switching it on

| Where | Key or setting | Notes |
|---|---|---|
| Options, Graphics, "Relit light" (Black Gate) | `config/video/relit/mode` | `yes` or `no` (`on`, `off` also read). Default `no`. Read at start-up, so restart after changing it. |
| Config | `config/video/hd_lighting` | The reference's name, read when `relit/mode` is off. |
| Environment | `EXULT_HD_LIGHTING` | Overrides both. |

The reference's own keys are read as theirs, each with its reference default: `hd_bloom`, `hd_tilt_shift`, `hd_vignette`, `hd_stereo`, `hd_ambient_occlusion`, `hd_terrain`, `hd_lut`, `hd_lut_strength`, `hd_crt`, `hd_water`, `hd_weather`, `hd_seasons`, `hd_clouds`, `hd_quality`, `hd_effects/*`. All have a row in `data/mui_config_keys.txt`. In phase 1 `hd_terrain`, `hd_water`, `hd_weather`, `hd_seasons` and `hd_clouds` have no effect on the picture, because those parts are not ported. Use `hd_terrain=0` and `hd_seasons=no` to match the reference's output.

## Data

`data/hd_lights.txt` keeps the reference's light row format. The per-game numbers that the reference has in C++ are rows in its `[bg]` section (`relit_data.cc`): `calendar`, `sky`, `palettes`, `shore`, `rock_flats`, `ships`, `street_lights`, `star_flat` and `unlit`. The values equal the reference's constants. A mod can override the file from its patch folder. With no row, a game gets no ships, rock, stars, street lights or palette ids (neutral defaults). The `[si]` section starts with the same engine rows (Britannia Relit uses the same numbers in both games, except `start_day=22`, their `Climate::start_day_si`). Then come Britannia Relit's own `[si]` rows from v0.2.1, verbatim: materials, snow, slopes, cave rock, wear finishes, windows and 50 magic rows. After them is a block of 20 rows marked `@overlay`, from our draft rows (`feature/relit-si-data` a423552b7). An overlay row is added only where it fills a gap in theirs. That is either a shape their `[si]` does not name at all (the serpent gate 160, barrier 301, Walls of Lights 380, 473, 475 and 615, death vortex 639, glimmer 566, and seven `dusted` shapes), or a tag that adds to a shape (`fountain` 153, 326 and 412; `hearth` 442, 831, 664, 712 and 872; `fire` 289 and 825; `daylight` 290, 291 and 954). A draft row for a shape theirs already covers is left out (46 rows). The file is read from `<DATA>/hd_lights.txt` on disk; it is not in `exult.flx`, so a build must place it beside the other data files.

## Checks

- `make check`: `relit_data_test`, `relit_stamp_test`, `relit_collect_test` and the existing tests.
- Parity against the reference on the PC (RTX 5080) with `tools/sir/relit-scenes`: 224 of 224 runs pass on the phase 1 scenes at four resolutions, at three levels (L1 the index and maps, L2 the pass targets, L3 the final image), with the actor mask rule in `thresholds.json` for the walking scene. Reference set: `golden\phase1-noterrain` (hd_terrain=0, hd_seasons=no).
- Stock unchanged: a build with the mode off is byte-identical to the base build on the harness scenes (`tools/sir/relit-ref/stock-base-shim.patch`, `relit-port-scenarios.ps1 -Deterministic`).
- Test-only hooks (`EXULT_DEV_SCRIPT`, `EXULT_SHIM_STEP_MS`) exist only when built with `RELIT_CAPTURE_SHIM`. A normal build has none of their strings. `EXULT_HIDDEN_WINDOW` is read in every build (it came with the GPU scaling tests); the shim uses that same hook.

### Serpent Isle parity (M3, 16 Dec)
Eleven SI scenes from their `places_si` (Monitor, Fawn, Moonshade, the Sleeping Bull, the Ice Plains snowfield, the snow mountains, Gorlab swamp, the ice cave, the Furnace's lava, the deep forest, the start beach), at 12:00, 18:30 and 23:00 at 960x600 and 12:00 and 23:00 at 1920x1080 (55 runs), `tools/sir/relit-scenes/scenes-si.tsv`, `run-scenes.ps1 -Game si`. Golden from their v0.2.1 build (`golden\v021-si-golden`); a second capture of the reference matches it in 55 of 55.
- Their rows alone, our build as shipped: 35 of 55 pass L1 to L3. The rest come from our base's SI `shape_info.txt` light fixes (782 is a wall and 998 a statue in SI, not lights; 926 gives no light; the burning urn 992 is bright). Their build still has the old rows, so walls 782 glow in Fawn and at the Furnace.
- With their `shape_info.txt` put in a scratch patch folder (`run-scenes.ps1 -PatchDir`): 45 of 55 pass. Fawn (5 runs) passes L1 and L2 and differs at L3 only by an NPC's bark text over the picture. Monitor (5 runs) differs by two items on the ground beside a body that our base does not place. Both are game logic, not light.
- The overlay rows change the final picture only at Monitor by day (MAE 0.19, 1.4 % of pixels: the shutters let in daylight) and the Sleeping Bull (MAE 0.002). In the swamp the `dusted` bit is set on reeds and brambles; it shows only with snow.
### Serpent Isle rows (24 Dec)
- **Scenes:** `scenes-si.tsv` holds all 24 of Britannia Relit's `places_si`, plus four interiors with the Avatar inside so the roof is hidden (a Fawn house beside the 782 walls, a Monitor house, a Moonshade building, the Sleeping Bull inn) and `si-fawn-782` for stills. That is 150 phase 1 runs.
- **Their SI data:** upstream master c9e6bef has no SI rows after v0.2.1, so nothing new was ported verbatim.
- **Gap rows:** `tools/sir/relit-si/check_si_rows.py` over the five towns found one lit shape with no row in their `[si]`: the artifact 649 (Moonshade 7, Ice Plains 1). It gets one `magic 649 own 1` row, marked `@overlay`. The other open shapes are water, ice, snow and terrain, which belong to later phases.
- **Parity on identical data:** both builds read the same `hd_lights.txt` and `si/shape_info.txt`. For the reference, `hd_lights.txt` goes in its data folder and `shape_info.txt` in a rebuilt `exult_si.flx` (`run-scenes.ps1 -NoCrc`), because a patch file can't remove the stock 782 light row. Scripts: `capture-si-data.sh` and `compare-si-rows.sh`, with the sea off (phase 3).
  - L1 and L2 pass in all 206 SI runs: phase 1 150, weather 36, air 20.
  - L3 fails only where the reference draws an NPC's bark and the clock over Fawn: 18 runs. That is game text, not light.
- **Vanilla delta:** against their build with stock data, every differing run is explained by the 782, 998, 926 and 992 light fixes or an `@overlay` row.
- **The 782 wall lamps:** they stay off. In SI 782 is a wall, not flaming oil (8d5285433, a bug fix). To light them anyway, put this in a patch folder's `shape_info.txt`:
  ```
  %%section version
  :7
  %%endsection
  %%section light_data
  :782/-1/5
  %%endsection
  ```
  It needs no code change.
- **Black Gate:** byte-identical to the base build (noterrain 208 of 208, walk 16 of 16). Against the 0.2.2 goldens the counts equal the sync's.
- **Stock unchanged:** with Relit off, trinsic-day, trinsic-night-still and britain-bakery, 3 runs each, are byte-identical to the base (18 of 18).
- **Speed (RTX 5080; six SI scenes at 1080p and 1440p, two repeats each, against `br022-hidden`):** on the presented-frame interval (`bench_present.py`), ours is at or below theirs in p50 and p95 in 12 of 12 pairs.
  - At 1080p both builds run at 10 ms p50.
  - At 1440p ours runs at 11-14 ms against their 12-87 ms.
  - Both builds have single 3-5 s stalls (the base's memory-growth stall). At 1440p ours has more, 2-4 a run, so the "no frame over 500 ms" gate waits on that fix.

## clang-tidy on the adopted code
James decided on 17 Dec that adopted Britannia Relit code is held to the bug-finding checks only, so it stays close to upstream and their later releases merge cleanly.
- `imagewin/relit/.clang-tidy` keeps `bugprone-*` (with the repository's exclusions), `clang-analyzer-*`, `clang-diagnostic-*` and `performance-*`, and drops the style families (`misc-*`, `modernize-*`, `readability-*`, `objc-*`). The repository's `.clang-tidy` enables no `cert-*` checks, so none are lost.
- `tools/sir/tidy-adopted-files.txt` lists the adopted files that sit outside that directory (`relit_*.cc`, `treelayer.cc`). Run them with `clang-tidy --config-file=imagewin/relit/.clang-tidy <file>`.
- Our own code keeps the full `.clang-tidy`, and rule 11 applies to it unchanged. No `NOLINT` comments are used.
- The 90 bug-class findings of batch 26 are fixed in the adopted files (an operand widened before the multiply, named ints for the four integer divisions used as floats, `floor(x + 0.5f)` for one rounding, one dead store removed). The values are unchanged: the Relit parity runs before and after are byte-identical (2668 dump files, 18 Dec). The same fixes, against Britannia Relit's own v0.2.1 sources, are in `.agents/tasks/relit/upstream-pr/` for Max.
## Timings against the reference

RTX 5080, same scenes, 600 frames after 120 warm-up, build b7926aa1e (details in the run notes, `speed.md`):

- p95 and mean frame time are at or below the reference's in all 8 scene and resolution pairs (1080p and 1440p).
- p50 is above the reference's in 2 of 16 runs, both at 1080p and within 1.2 ms (night-still 9.07 against 7.94 ms; night-walk 8.34 against 7.83 ms). The cause is the base animating objects on one 100 ms tick. Relit mode spreads those repaints over the next frames; the rest is left for the rule 9b speed work.
- The rule 9b targets (p50 8 ms and p95 16 ms at 1080p) are not applied to phase 1.

Against their v0.2.1 build (M2 and M4, 16 and 17 Dec), the work time is summed with the paint field counted as 0 on a frame where it equals the frame before. The `track` paint field keeps the last paint's cost on frames that drew nothing. Their build paints on nearly every frame (water and wildlife), so this changes only ours.
- Night-still at 1080p, two runs each: ours p95 11.57 / 11.64 ms and mean 9.03 / 8.90 ms; theirs p95 15.07 / 15.43 ms and mean 10.69 / 10.50 ms. Summed without the correction, ours showed a mean of 10.8 ms against 10.5 ms, and the paint median 2.9 ms against 1.7 ms. Both came from the held paint value.
- Night-walk at 1440p: the first run's 37.86 ms p95 was the held value too. Corrected, it is 26.67 ms, against 30.9 to 32.1 ms for theirs.
- A burst of dirty areas spread over later frames kept each one grown by the trees' 10 px reach while it waited, and grew it again when it was painted. It now waits at its own size.

## Limits

- Serpent Isle runs on their rows. The overlay rows are drafts, not yet tuned by eye.
- Phase 2 (`docs/relit_weather.md`) brought the Climate weather and seasons, the ground's wet, snow and ice, the water pass and the drips.
- Phase 4 (`docs/relit_weather.md`) brought the air pass and its feeders (breath, impacts and scorches, effect lights, smoke, leaves, wisps, dragon fire). Not ported: terrain raise, the sea simulation and wakes, creatures and wildlife sprites, carpets, sleep lapse.
- Windows with Vulkan only until the Metal headers exist.
- Not copied from the reference, by decision: sounds (their CC BY-NC files are never copied), tactical combat, respawn, voices and the intro video, and from 0.3.0 the World Builder, creature motion and cyclops walk, party formation, the RGB-D feed and the wildlife and terrain-raise changes (`docs/relit_sync_032.md`).

## What is next

Terrain raise, the air and sea passes, the creatures and effects above, then tuning the Serpent Isle overlay rows by eye. Metal headers for the Apple build.

## Credit

The renderer, the shaders, `hdlights.*`, `colorlut.*`, the G-buffer design and the stamping rules are Britannia Relit's work (Britannia Relit <britannia.relit@gmail.com>), used under GPL-2.0-or-later. Every file keeps its original header; our changes carry a `changed from f2fdb21:` note. Commits that adopt their code carry a `Co-authored-by` trailer and name the source. Credit is also in `AUTHORS`. The `[si]` rows of `data/hd_lights.txt` above the `@overlay` block are theirs (v0.2.1, 14347067c), copied unchanged.

## Sync to Britannia Relit 0.2.2 (master c9e6bef)
Two upstream commits follow the v0.2.1 base (14347067c); the renderer, shaders, `hdlights`, `colorlut` and data are byte-identical between v0.2.1 and master.

| commit | what | decision |
|---|---|---|
| 87d4525 (0.2.2, 16 Dec) | Windows: ask SDL's GPU renderer for the Vulkan driver (SDL tries Direct3D 12 first, the shaders are SPIR-V only); `SDL_GPU_DRIVER`, if set, still wins. Also branding (credits scroller, `--version` banner, "Relit Options", Info.plist and .rc strings) and a dev-script listing tweak. | The Windows hunk is ported, in `Image_window::create_scale_surfaces`, under `#ifdef _WIN32` and `hd_lighting_wanted`. It runs before our scaler renderer block, which then skips. Changed from 87d4525: placement only. The branding and dev-script changes are not applicable. |
| c9e6bef (22 Dec) | Removes `docs/usecode.dis` (Exult's own file, not a Relit import) from their packages. | Not ported. We import no usecode from Relit and ship no `usecode.dis` in any installed build. |

With Relit off, or on a non-Windows build, the new code does not run.
## Frames in flight (fix/relit-memory-stall, 24 Dec)
`Light_renderer::prepare` now waits for the fence of the frame before last, so the CPU is never more than two frames ahead of the card. It does this by submitting an empty command buffer each frame and keeping its fence (changed from f2fdb21).
- **The bug.** Nothing in the lighting path waited on the card. Every frame maps the cycled upload buffer (about 55 MB at 1440p) and cycles the input textures, so each queued frame kept its own copies alive. When the present doesn't throttle, the queue grew without limit, as on the hidden window the tests use. Memory reached 18-21 GB and `SDL_MapGPUTransferBuffer` stalled for 2-5 s, once 39 s, every few seconds.
- **The reference has the same code path.** It hits the same growth in about half its hidden runs (14 of 32 in the 0.2.2 matrix), so the bug is upstream too.
- **Measured on the PC, hidden, night-still p4** (`tools/sir/relit-scenes/memory-stall-test.sh`): the peak working set was 1.06 GB at 1440p (three runs) and 0.65 GB at 1080p (two runs). The longest frame was 52 ms and 28 ms. Before the fix: 18-29 GB, with frames of 2-39 s. The reference's run that didn't grow peaked at 2.1 GB.
- **Output is unchanged:** all 510 parity runs are byte-identical to the build before the fix, and Relit off is untouched.
- **Timings now include the GPU's own time.** The wait shows up in the `present` part of the frame, because the CPU can no longer run ahead. A frame that used to look like 8 ms of CPU work at 1080p now shows the card's real 14-20 ms. Throughput (frames per second over a run) went up in 15 of 16 scene pairs against the reference and is level in the 16th.
## Sync to Britannia Relit 0.3.2 (735b384)
The renderer, shader and data step (the relief step is separate). Full story, credit and per-issue table: `docs/relit_sync_032.md`.
- Shaders: v0.3.2's air, crt, lighting, post and water shaders, `frame.glsl`, new `powder.glsl` and `verge.glsl`, with their SPIR-V headers. The scene uniform block gained the mist trails and dragon jets at its tail; `static_assert`s in `lightrender.cc` tie the offsets to `frame.glsl`.
- Weather: rain, snow and fog ease towards the eggs' values; puddles and settled snow recede more slowly (#7). Nothing falls in a crystal ball (`void_view`, #18). The roof over an upper floor, a wall top or a cave room beside a house is the hidden roof above it (#16, #19; `Relit_roof_above_shown` in `relit_collect_core.cc`).
- Data: `shut_frames` for the SI shutters (#10), `patch` for cave ground (#14), `snowcap` gives a stone base (#20), `material 63:16-19,28-31 void` (#18).
- CRT: `hd_crt_ui` (yes) draws menus and conversations through the tube, `hd_crt_flat` (no) drops the curve (#13).
- Dragon jet and mist trails in caves.
- Shared-engine fixes, on in every mode or with Relit on only as stated in `docs/relit_sync_032.md`: the explosion-starts-conversation hang (#9) and the Guardian's face (#21, Relit only).
