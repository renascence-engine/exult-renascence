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

`data/hd_lights.txt` keeps the reference's light row format. The per-game numbers that the reference has in C++ are rows in its `[bg]` section (`relit_data.cc`): `calendar`, `sky`, `palettes`, `shore`, `rock_flats`, `ships`, `street_lights`, `star_flat` and `unlit`. The values equal the reference's constants. A mod can override the file from its patch folder. With no row, a game gets no ships, rock, stars, street lights or palette ids (neutral defaults). The `[si]` section is empty until the Serpent Isle phase. The file is read from `<DATA>/hd_lights.txt` on disk; it is not in `exult.flx`, so a build must place it beside the other data files.

## Checks

- `make check`: `relit_data_test`, `relit_stamp_test`, `relit_collect_test` and the existing tests.
- Parity against the reference on the PC (RTX 5080) with `tools/sir/relit-scenes`: 224 of 224 runs pass on the phase 1 scenes at four resolutions, at three levels (L1 the index and maps, L2 the pass targets, L3 the final image), with the actor mask rule in `thresholds.json` for the walking scene. Reference set: `golden\phase1-noterrain` (hd_terrain=0, hd_seasons=no).
- Stock unchanged: a build with the mode off is byte-identical to the base build on the harness scenes (`tools/sir/relit-ref/stock-base-shim.patch`, `relit-port-scenarios.ps1 -Deterministic`).
- Test-only hooks (`EXULT_DEV_SCRIPT`, `EXULT_SHIM_STEP_MS`, `EXULT_HIDDEN_WINDOW`) exist only when built with `RELIT_CAPTURE_SHIM`. A normal build has none of their strings.

## Timings against the reference

RTX 5080, same scenes, 600 frames after 120 warm-up, build b7926aa1e (details in the run notes, `speed.md`):

- p95 and mean frame time are at or below the reference's in all 8 scene and resolution pairs (1080p and 1440p).
- p50 is above the reference's in 2 of 16 runs, both at 1080p and within 1.2 ms (night-still 9.07 against 7.94 ms; night-walk 8.34 against 7.83 ms). The cause is the base animating objects on one 100 ms tick. Relit mode spreads those repaints over the next frames; the rest is left for the rule 9b speed work.
- The rule 9b targets (p50 8 ms and p95 16 ms at 1080p) are not applied to phase 1.

## Limits

- Black Gate only. No Serpent Isle rows yet; the water-colour tests in `frame.glsl` and `lighting.frag` stay in the verbatim shaders, so the Serpent Isle palette sets come with that phase.
- Not ported: terrain raise, weather and Climate sampling, seasons, water, air and sea passes, leaves, smoke output, wisps, creatures, drips, fountains, footprints, breath, carpets, wakes, impacts, dragon fire, effect lights, sleep lapse.
- Windows with Vulkan only until the Metal headers exist.
- Not copied from the reference, by decision: sounds, tactical combat, respawn, voices and the intro video.

## What is next

Terrain raise and the Climate weather (and a re-check against the reference's default settings, `golden\phase1`), the water, air and sea passes, the creatures and effects above, then the Serpent Isle rows. Metal headers for the Apple build.

## Credit

The renderer, the shaders, `hdlights.*`, `colorlut.*`, the G-buffer design and the stamping rules are Britannia Relit's work (Britannia Relit <britannia.relit@gmail.com>), used under GPL-2.0-or-later. Every file keeps its original header; our changes carry a `changed from f2fdb21:` note. Commits that adopt their code carry a `Co-authored-by` trailer and name the source. Credit is also in `AUTHORS`.
