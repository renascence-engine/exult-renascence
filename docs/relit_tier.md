# The Relit render tier
Edition: T (shared technology). Branch `feature/relit-tier`. Card: `.agents/tasks/pm/cards/relit-gpu-world-pass.md`.
An opt-in tier for strong graphics cards. The world is lit on the GPU with the look of Britannia Relit: sun and moon
shadows, lamp shadows, glow and bloom, ambient occlusion, a colour grade and a vignette (a tilt-shift blur is there but off
by default). The CPU Shaded light stays the fallback and is
what you get with the option off, with no GPU renderer, or if anything in the GPU path fails.
## How it works
- The shaded-light recorder (`shadedlight.cc`) still records the frame: the unlit picture (palette indexes), height,
  facing and normal planes, the lights and the sun. With the option on and the pipelines built,
  `Shaded_light::relit_show` hands those to `Gpu_world::render` (`imagewin/gpuworld/gpuworld.cc`) instead of running the CPU
  light and colour passes.
- `Gpu_world` runs Britannia Relit's four passes on the SDL GPU device of the window's renderer (SDL 3.4, the device from
  upstream PR #1066): occlusion and blur per group of lights, lighting, then post (grade, tilt-shift, vignette, colour
  look table). The result is an SDL texture drawn over the game and under the gumps.
- The recorder's rows become the GPU's two RGBA8 planes (`Shaded_light::relit_convert_rows`, `Gpu_world_core::Make_row`) in
  bands on the light pass's worker threads (`run_bands`, one band at one thread), so the conversion scales like the CPU
  light pass it replaces.
- Pipelines are made on a worker thread. Until `RELIT: ready` is logged the CPU path draws. A pipeline, texture or submit
  failure logs `RELIT: fallback cpu (reason)` and the CPU path takes over for good (until the option is toggled).
- The packing of planes and uniforms is plain C++ with no SDL (`gpuworld_core.*`, tested by `gpuworld_test`). Each pass is
  a self-contained shader with explicit inputs and outputs, so it can move to a compute pass later (policy rule 12).
- Shaders ship precompiled in three formats (`gpuworld_{spirv,metal,dxil}.h`, picked by `SDL_GetGPUShaderFormats`).
  `imagewin/gpuworld/compile_gpuworld.py` builds them; the `ci-relit-shaders` job checks the SPIR-V and Metal headers
  against the script and makes the DXIL (there is no `dxc` on the Mac).
- **Unchanged frames cost no GPU work.** `Gpu_world::render` keeps the uniform blocks of the last frame drawn. If the blocks
  are identical and no plane row, palette or look table changed, it returns at once and the output texture stays as it
  was (`cached_frames()` counts these). Nothing runs on a timer.
- **Lamp posts match the CPU path** (fix/lamppost-falloff). Lights whose `shaded_light.txt` row sets the soft flag (16;
  SI's lit lamp 526 at radius 12) reach the shader with radius x1.275 and gain x0.829, which brings Britannia Relit's
  falloff curve closest to the CPU path's soft curve (least squares, RMS 0.03 of the peak; `Gpu_world_core::soft_radius`,
  `soft_gain`). The shaders are unchanged. Rows with the hidden flag (8; SI's lamp disc 440) are not drawn while shaded
  light is lit, which covers the Relit route as well (`Shaded_light::hides`).
## The look (feature/relit-look)
Phases 1 and 2 of the port of Britannia Relit's look, so the tier matches their demo frames. Each is in `gpuworld_core.*`
(plain C++, tested) and `gpuworld.cc` (the passes).
- **Glow and bloom** (`glow.frag`, `bloom.frag`, copied unchanged). A pixel's glow byte (normal plane, blue) and glow kind
  (alpha) say how strongly the bright parts of a light source shine by themselves (`imagewin/gbuffer.h`). `glow.frag` makes
  half-size light from them, `bloom.frag` blurs it across and down at half size and again at quarter size, and `post.frag`
  adds it (`bloom` x 0.6 and x 0.9). The passes run only when an object with glow is in the frame (a frame without one costs
  nothing extra) and when `bloom` in `relit_look.txt` is above 0.
- **Ambient occlusion** (`ao.frag` and `blur.frag`). How enclosed each pixel is over six tiles, kept out of the sky light
  (`lighting.frag`), with Felucca's shadow by night in the green channel. `ao` in `relit_look.txt` is its strength; 0 skips the
  pass (it still runs by night while the second moon is up).
- **All 14 materials and the flag bits.** `Gpu_world_core::Material` has every `MAT_*` of `frame.glsl`; the byte also holds
  Raised (from the recorder), and Coastal, Laden and Dusted (from data). A shape's material comes from `hd_lights.txt`, then
  `environment.txt`, then the recorder's face, so with no rows the output is what it was.
- **The roof map** (`Make_roof_map`). With `config/video/roof_map/weather` on, `Environment`'s sheltered columns become the
  192 x 160 tile map the shaders read for rain and snow kept off sheltered ground and for dimming rooms (`u_roof`). It is
  rebuilt only when the view nears its edge or the shelter grid is rebuilt. With the option off the shaders see an open
  sky as before. `u_ceil` (the hidden-roof plane) is still empty.
- **Defaults.** `tilt_shift` is 0 (the blurred band at the top and bottom was not wanted). The lamps are Britannia
  Relit's (`lamp_falloff relit`: their `Light_for`, from the light's brightness on the game's scale b, from an
  `hd_lights.txt` row, else the game's `light_data`, else our `shaded_light.txt` brightness as `(percent - 50) / 10`:
  radius `24 + 18 b + 1.5 b^2` pixels and `1 + 0.4 b` times the linear colour, with no CPU-curve fit; our radius and
  brightness rows and the Radius, Brightness and Softness sliders do not apply on the Relit path; area lights keep ours).
  A lamp (b 7) now reaches 223 pixels at 3.8 times its colour, where it was 128 pixels at 1.2 (gate 1: dim, hard pools). So is the
  sun (`sun_model relit`: the sun's path by the hour, its colour from `sun`, `sun_low` and `sun_gain`, and the warm grade at
  dawn and dusk). `ours` for either gives the Shaded path's values. The Shaded CPU path is untouched. The sun shines
  outdoors by the clock: between 5:00 and 21:00, so it is up before the Shaded path's 6:00.
- A format's missing shader (DXIL until the `ci-relit-shaders` job makes the three new ones) skips its pass: no halo, no
  occlusion.
## hd_lights.txt
Bundled per game (`data/{bg,si}/hd_lights.txt`), or replaced whole by `<PATCH>/hd_lights.txt`. The row syntax is Britannia
Relit's `data/hd_lights.txt`; the Black Gate file holds their `[bg]` rows (their header kept). Rows read:
`material <shape>[:<frame>] <name>` (solid, rounded, stone, roof, water, swamp, forest, grass, sand, track, void,
polished, cave), `light <shape> <frame>|* <brightness>|- ...` (only the brightness: the glow it gives; 0 turns it off; `-`
the game's `light_data`), `magic`, `gold`, `solid_shade`, `dragon`, `drake` (glow kinds), `dusted`, `laden`, `surf` (flag
bits), `rounded`, `stony` and `roof` (name words, kept), and `glow <shape>[:<frame>] <strength> <kind>` (ours). Every other
row of theirs is read past without a check. A bad row of those kinds ignores the file (`RELIT: ... hd_lights.txt: line N:
why`). The glow of a light is Britannia Relit's `min(24 + 3 b, 40)` for brightness `b` (candle 1, torch 5, lamp 7).
Rule 13: Exult's `shape_info.txt` has no glow, material or bevel columns for the GPU tier and `environment.txt` has nine
classes, not their 14; the format is adopted so the Black Gate rows stay checkable against theirs. The glow of an unlisted
light still comes from the game's own `light_data`.
## Why this design
Rule 13: it builds on #1066's GPU device and shader chain, the recorder, `environment.txt` materials, `Lut_look` tables and
the `<PATCH>` override convention. The only new data file is `relit_look.txt`, because the sky, sun and grade constants
have no existing home. Our sun model is kept (James, 12 Dec: "your GPU tier is better than relit"), so the GPU and CPU
shadows fall the same way.
## Config
| Key | Default | Meaning |
|---|---|---|
| `config/video/relit/enabled` | no | The tier. Needs shaded light on with its colour option, and the GPU renderer (`scaler_gpu` auto or yes). Options row "Relit light (GPU)" (ids 0x1340-0x1341). |
Debug environment: `EXULT_RELIT_FAIL=pipeline` forces the fallback. The keys `quality`, `occlusion_scale`, `sun_steps` and
`grade` reserved in the registry are **not built** (see "Not done").
## relit_look.txt
Bundled per game (`data/{bg,si}/relit_look.txt`), or replaced whole by `<PATCH>/relit_look.txt`. One key per line, numbers
in linear light: `sky sky_night bounce bounce_night sun sun_low fog` (R G B), `grade_dark grade_light grade_dark_night
grade_light_night` (R G B and a fourth number), `sun_gain moon_gain tilt_shift vignette bloom ao` (one number; 0 turns the
effect off; `tilt_shift` is 0 by default, `bloom` 1.6 and `ao` 1.2 are Britannia Relit's middle levels), and `lamp_falloff`
and `sun_model` (the word `relit` or `ours`). A bad line ignores the whole file: `RELIT: ... relit_look.txt: line N: why`, then the bundled copy is used
for a bad patch file, or the built-in values (the same as the bundled ones) for a bad bundled file. No file means the
built-in values. The file is read only while the option is on.
## Edition and wiring
Edition T. Wired in the wiring commit (66af8ee08): `Makefile.common`, the msvc project and filters, the iOS project, `data/mui_config_keys.txt`,
`data/exultmsg.txt`, the Options row, the settings manifest (`display/relit`, graphics/light, cost gpu), `AUTHORS`. The
autotools lists were added with the module. `data/{bg,si}/flx.in` and the resource names came with the data file.
## Tests
- `make check`: `gpuworld_test` (planes, overhang, material table, lights, `Fill_frame`, the `relit_look.txt` parser with
  ten malformed cases, sky and moon values, the look-table mix).
- `gpuworld_test` also covers the `hd_lights.txt` parser (a good file, a bad row, other row kinds read past, later rows win,
  the bundled Black Gate file), the 14 materials and flag bits, the glow bytes, the roof map bytes, the falloff and sun models.
- `tools/sir/relit-scenarios.sh [-b BASE_EXULT]`: option off (no `RELIT:` line, and the base binary's picture), no GPU
  device, `scaler_gpu=no`, `EXULT_RELIT_FAIL=pipeline`, one light-pass thread, and a corrupt `relit_look.txt`. Windowed
  (the tier needs a GPU device); a scratch config and folder per run.
- `tools/sir/relit-geometry-test.sh`: no bent paths at 960x600, 1146x480 and 1720x720, day and night. Windowed; CI can run
  only its `--self-test`.
- `tools/sir/relit-parity.py`: the look targets on the four approved scenes (`.agents/tasks/relit/tier/calibration/approved/`).
- `tools/mui/tests/options-coverage.mui` and `options-manifest.mui` count the new row (172).
## Timings against the budget (policy rules 9 and 9b)
Budget: p50 <= 8 ms and p95 <= 16 ms at 1080p, p50 <= 16 ms at 1440p on James's PC (RTX 5080, Ryzen 9800X3D); the Shaded
tier keeps the rule 9 budgets on the MacBook. Measured 13 Dec under the bench lock; full tables and commands in
`.agents/tasks/relit/tier/budget-results.md`. A frame is a main-loop pass that presented a frame (`SHOWN-TIMING`),
animation fps 20, vsync off, windowed. Scenes: Fawn at night still and walking (`tools/test/tests/perf_bench.uc`), and on the
Mac the Fawn street at noon.

| Where | Mode | 1080p p50 / p95 | 1440p p50 / p95 | Budget |
|---|---|---|---|---|
| 5080, D3D12, release build | Relit | 17.2-17.7 / 27.1-28.1 | 29.7-32.0 / 41.8-44.7 | fails |
| 5080, Vulkan | Relit | 16.5-19.1 / 27.3-28.5 | 29.1-31.0 / 44.2-45.3 | fails |
| 5080, D3D12, 1 light thread | Relit | 37.1-37.9 / 48.6-52.2 | 61.7-66.4 / 78.0-79.9 | (report) |
| 5080 | Shaded CPU (option off) | 27.0-28.1 / 37.8-38.9 | 48.3-48.8 / 60.5-65.1 | (reference) |

**The Relit budget is not met** (about 2x over at both sizes). On the 5080 the tier is 10 ms faster than the CPU path at
1080p, but the CPU work it keeps costs more than the whole budget: the map paint is 7.5 ms a full paint, 5.4 ms of it the
recorder; the plane conversion 3.3 ms; the show (about 18 MB of planes uploaded per full paint, four passes, present)
about 6 ms. The GPU passes are not the limit. Day-street and fight were not run on the PC (no bench usecode for them in
the mod there).

MacBook (M3 Pro, Metal), Shaded CPU path (option off): 960x600 and 1146x480 pass (p50 4.0-6.3 ms, p95 17.0-19.8 ms;
1 thread p95 29-47 ms against 50). 1720x720: night scenes pass (p50 8.2-8.7, p95 27-28); day-street p50 18.35 ms is over
the 16 ms (the CPU path, unchanged by this branch). The Relit tier on the Mac: p50 4.9-10.2 ms, p95 15.5-22.1 ms at
every size, never slower than the CPU path's p95.

Cold pipeline compile: D3D12 2.2 s and Vulkan 2.3 s on the first run after a build (the driver cache is then warm: 4 ms);
Metal 3-18 ms. The CPU path draws meanwhile. AMD and Intel are unmeasured.
## Proofs
- Option off: no `RELIT:` line and the recorder is untouched (no new planes are recorded). Against a base build
  (56970e0ff, the branch's base, built in its own worktree on 13 Dec): `run-headless.sh 0x1E01` PASS on both, 191
  self-test lines each, the SIR-SELFTEST, SHADED, TEST and AUTOTEST lines identical; `relit-scenarios.sh -b` gives the
  same picture as the base binary (mean abs difference 0.04 per channel; townsfolk move between runs).
- Fallbacks (`relit-scenarios.sh`, Black Gate, noon street, 960x600, Metal, 13 Dec): no GPU device (SDL dummy video),
  `scaler_gpu=no` and `EXULT_RELIT_FAIL=pipeline` each log `RELIT: fallback cpu` and the last two give the CPU picture
  (mean abs difference 0.04 and 0.05, limit 2.0). One light-pass thread: the tier still draws (`route gpu`). A corrupt
  `relit_look.txt`: logged, ignored, the tier still draws. Toggled 15 times while the pipelines build: no crash.
- A real fallback on Windows: before the D3D12 fix below, the 5080 logged `RELIT: fallback cpu (pipeline 0: ... 0x80070057)`
  and drew the CPU picture, so the fallback works on a driver failure as well as on the forced one.
## Proofs of feature/relit-look, phases 1 and 2 (14 Dec, MacBook)
- `make check`: 12 of 12 tests pass, `gpuworld_test` included (new: the `hd_lights.txt` parser and the bundled Black Gate
  file, 14 materials and flag bits, glow bytes, roof map bytes, falloff and sun models).
- Stock unchanged: Black Gate at Trinsic, noon, 960x600, SDL dummy video driver, `relit/enabled no`, the debug dumps of this
  build against the base build (`feature/relit-tier`, `--nocrc`). Mean absolute difference of the unlit and lit pictures
  0.028 and 0.012 per channel, the same as two runs of one binary (0.028 and 0.010: townsfolk move).
- Not run: the GPU passes (a GPU device needs a window; no visible windows on the Mac) and the PC build, sanitiser and
  `ci-relit-shaders` runs (the push for CI was refused). The new shaders are Britannia Relit's own SPIR-V; the DXIL for the
  three is made by CI, and until then a D3D12 device draws without halo or occlusion.
## Gate 1 fixes (14 Dec)
- Lightning stayed lit on the Relit path: the flash ends only once a paint has shown it, and that was marked by the CPU
  weather pass, which the Relit path skips. The Relit pass now marks it too (James's log: 18 flashes on `route gpu`).
- Lamps: Britannia Relit's reach and strength (see Defaults). Ground light from a lamp 4 lifts up, by tiles away: before
  1.17, 0.67, 0.12, 0.004 at 0, 3, 8 and 14 tiles (gone at 12.8); after 4.67, 3.63, 1.40, 0.40 (to 28 tiles).
- The night sky and bounce are already theirs (`compute_sky`'s 0.070 0.085 0.16 and 0.015 0.015 0.03); the dark nights came
  from the lamps. Light heights were not zero (top of the box, the same units as the planes).
- Run: `make check` and `gpuworld_test` (Relit_lamp, Relit_brightness_of) on the Mac. The GPU frame cannot be drawn
  headless on the Mac (SDL offscreen and dummy have no GPU device); James judges it in play.

## Gate 1 fixes, second round (14 Dec)
James in play: the party under a Fawn street lamp nearly black, each pool ending in a hard ring, walls and kerbs unlit, the
flash too brief. One cause for the first three: the light only reached the ground.
- **The light's own box was empty.** `Fill_lights` left the third vec4 of each light (their `half_x, half_y, z_min,
  z_max`) at 0, so `trace()` skipped nothing. Below a top face the surface plane counts as solid all the way down, so the
  lamp post's own art stood in for a slab and shaded every ray that came near the lamp: everything but the flat ground
  near the post was in its shadow, and the pool stopped in a sharp ring (trace.glsl says the same of their own bug). Each
  light now gets its object's box, as their `collect_lights` gives: half its 3D size plus 1 unit, from 1 unit under its
  base to 2 units over its top.
- **People had no Actor flag.** Their pixels were top faces of material Organic, so a figure was a solid column that
  shaded itself (and leaves let a little through). An NPC's shape (`Shape_info::is_npc`) now gets the Actor flag and the
  Person material, as their `Object_stamp`; the shaders already treat those as figures.
- **The flash** on the Relit path is a timed curve from the strike: full for 120 ms, then easing to 0 by 520 ms. The game's
  own flash, and so the Shaded path's and Britannia Relit's, is one 25-50 ms tick. The frames are repainted while it fades.
- `EXULT_RELIT_LOG_LIGHTS=N` logs N frames: every light as the GPU gets it (screen and world point, radius, colour, own
  box) and the surface and normal planes at the Avatar's pixels and at the wall face nearest the first light.
- Tests (`gpuworld_test`): CPU twins of `falloff()` and of the occlusion trace on a lamp post, a wall and a person.
  Before: the person and the wall get 0. After: the person gets 1.19, the wall 1.38, and the pool 0.91 next to the post,
  with no step between neighbouring texels over 0.0154 out to 80 units. The flash stays over half for at least 4 frames
  at 20 fps, never rises again, and is 0 from 520 ms on. The GPU frame itself is not drawn headless on the Mac (no GPU
  device without a window).

## Vulkan and D3D12
- D3D12 links the vertex and pixel shader signatures by register. The full-screen vertex shader writes `v_color` and `v_uv`;
  three of Relit's pixel shaders read only `v_uv`, so their DXIL put it in register 0 and pipeline creation failed
  (E_INVALIDARG). `compile_gpuworld.py` now gives every pixel shader's HLSL input both members (`link_inputs`); the SPIR-V
  and Metal are unchanged (they link by location). The DXIL header is made by the `ci-relit-shaders` job (dxc), which now
  uploads it even when it finds the committed header stale.
- On the 5080 both drivers build all four pipelines and draw (`RELIT: ready in 2203 ms (direct3d12)`,
  `ready in 2340 ms (vulkan)` with `SDL_GPU_DRIVER=vulkan`, then `route gpu`). CI builds Linux, macOS, MinGW and MSVC with the
  headers and runs spirv-val on the SPIR-V.
- Over SSH alone the process runs in session 0 and gets no D3D12 swap chain; the PC bench runs from a scheduled task in
  the desktop session.
## Sanitisers, leaks, static analysis (rules 10 and 11)
- ASan+UBSan (`-g -O1 -fsanitize=address,undefined`, worktree `relit-tier-asan` at 59e653a4c) on `relit-scenarios.sh`:
  PASS, zero reports. TSan (worktree `relit-tier-tsan` at 59e653a4c): PASS, zero reports (the plane conversion now runs on
  the light-pass workers, so it was re-run).
- `MallocStackLogging=1 leaks --atExit` on the Serpent Isle day street, option on and off, same binary: 1035 leaks both
  times, none in the tier (game objects and AppKit, present with the option off).
- clang-tidy 19 with the repo `.clang-tidy`, `clang-tidy-diff` on every line changed since the base: every bugprone,
  performance and clang-analyzer finding fixed or, for flushed log lines and SDL's own macro, NOLINT'd with a reason.
  Left (style only): misc-include-cleaner 165, readability-implicit-bool-conversion 83, readability-math-missing-parentheses
  74, readability-isolate-declaration 12, readability-avoid-nested-conditional-operator 11, modernize-use-auto 3,
  readability-redundant-casting 2. Compiler warnings at the repo's -Wall -Wextra set: zero.
## Not done, and what next
- **The 5080 budget.** The next costs to cut are on the CPU: record only the rows that changed and upload only those rows
  (today a full paint uploads every plane), make the recorder itself cheaper, and keep the map paint off the path while
  nothing moves. The GPU passes have room.
- `occlusion_scale` (occlusion at half resolution) and `sun_steps` (a cap on the sun trace) need a change in
  `occlusion.frag`/`trace.glsl` and so new SPIR-V (CI's glslang). Not built, no config key.
- The CRT filter (their `post.frag`/`crt.frag`) as a separate off-by-default pass: not started; planned as
  `feature/relit-crt` after this branch.
- Sea, snow, puddles, footprints and air (fog, god rays, motes): not ported (phases 3-5 of feature/relit-look).
- Fight and day-street benches on the PC; idle CPU on a still lit scene; AMD and Intel compile times.

## Budget waiver (rule 9b)

Rule 9b budget waived by James Kelly, 13 Dec 2026. The Relit tier ships over its 9b budget (5080, 1080p p50 16.5-19.1 ms, p95 27.1-28.5 ms; 1440p p50 29.1-32.0 ms) under these conditions:
- Relit is opt-in and never the default.
- The CPU Shaded path stays as the fallback, and Classic is untouched.
- The CPU-side work (partial plane upload, cheaper recorder) is scheduled in relit-cpu-side.md, aiming for the 9b budget.
- Not yet measured: the fight scene, day-street on the 5080, and idle CPU.
The waiver is reviewed when relit-cpu-side lands.

## Credits and licence
The shaders and the pass sequence follow Britannia Relit (https://github.com/britannia-relit/britannia-relit,
commit f2fdb21680d1b3383d1d5e1d78c749745df64479, GPL-2.0-or-later). Their copyright and licence headers are kept in the
copied files, our changes are noted where they are made ("Changed from there" in `shaders/README.md`, `gpuworld.h`, `gpuworld_core.h`; the shader sources are unchanged), and the source is public in
si-restoration/exult-sir. Their sounds (CC BY-NC 4.0) are not used. Credit is in `AUTHORS`.
