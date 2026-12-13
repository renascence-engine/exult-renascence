# The Relit render tier
Edition: T (shared technology). Branch `feature/relit-tier`. Card: `.agents/tasks/pm/cards/relit-gpu-world-pass.md`.
An opt-in tier for strong graphics cards. The world is lit on the GPU with the look of Britannia Relit: sun and moon
shadows, lamp shadows, glow, a colour grade, a tilt-shift and a vignette. The CPU Shaded light stays the fallback and is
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
grade_light_night` (R G B and a fourth number), `sun_gain moon_gain tilt_shift vignette` (one number; 0 turns tilt-shift and
vignette off). A bad line ignores the whole file: `RELIT: ... relit_look.txt: line N: why`, then the bundled copy is used
for a bad patch file, or the built-in values (the same as the bundled ones) for a bad bundled file. No file means the
built-in values. The file is read only while the option is on.
## Edition and wiring
Edition T. Wired in the wiring commit (66af8ee08): `Makefile.common`, the msvc project and filters, the iOS project, `data/mui_config_keys.txt`,
`data/exultmsg.txt`, the Options row, the settings manifest (`display/relit`, graphics/light, cost gpu), `AUTHORS`. The
autotools lists were added with the module. `data/{bg,si}/flx.in` and the resource names came with the data file.
## Tests
- `make check`: `gpuworld_test` (planes, overhang, material table, lights, `Fill_frame`, the `relit_look.txt` parser with
  ten malformed cases, sky and moon values, the look-table mix).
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
- Bloom, sea and weather passes: absent (`post.frag` binds no bloom textures).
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
