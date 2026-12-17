# Relit weather on the ground and the water pass (Britannia Relit port, phase 2)

Phase 2 of the Relit port brings Britannia Relit's weather into Relit mode: the seasons' weather (`Climate::sample`), the
ground it leaves (wet, snow lying, frozen puddles), the rain grid, the snow, wet and ice surfaces of `lighting.frag`, the
water pass (`mask.frag`, `shore.frag`, `water.frag`: puddles, rivers, fountains and ponds) and the eaves' drips after
rain. It is the reference's code, Britannia Relit v0.2.1 (14347067c), with the regions moved to data. Relit mode stays
off by default; with it off, nothing here runs and the frame is the base build's (byte-identical, see Checks).

## How it works

- **Climate** (`relit_climate.{h,cc}`, `relit_climate_core.h`). The weather over a tile at a time is worked out from the
  game clock alone, so nothing is saved: fronts drift in from the west over smooth noise, the seasons move the
  temperature and the wet, and each region adds its own (more storms, fog, cold, a grey sky, a desert, mild winters).
  The ground is the last 15 days of that weather stepped hour by hour (snow settles and melts, puddles fill, freeze and
  dry). `Climate::update` runs once a frame where the Avatar is; the ground is worked out afresh each game hour (or
  after a move of more than 48 tiles) and eased between the hour's start and end. In a thunderstorm it starts the
  engine's own `Lightning_effect` now and then (Exult's thunder; no Britannia Relit sound is used).
  The arithmetic is in `relit_climate_core.h`, header only and free of game state, so the unit test runs the same code
  as the game.
- **Frame state** (`relit_frame.cc`, `Game_window::update_lighting`). Rain, snow, gale and fog come from the game's own
  weather effects and, with the seasons on, from the Climate; wetness, snow cover and ice ease towards the ground's.
  The rain grid (`showers`) samples the Climate at 4 x 4 points 32 tiles apart, fixed to the world, once a game minute.
- **Drips** (`relit_collect.cc`). After rain (wetness above 0.15), roofs in view drip from one point of their south or
  east edge, nearest the middle of the view first, up to 32.
- **Shaders.** `lighting.frag` (snow by facing, banks, drifts, the `Dusted`, `Laden` and `Bare` bits, footprints from
  the print map), `mask.frag`, `shore.frag` and `water.frag` are the reference's, unchanged. The water pass runs
  (skip mask 2); the air pass (rain and snow drops, breath, fireflies) is phase 4 and stays left out.
- **Weather effects** (`effects.{h,cc}`). `Storm_effect` takes a `thunder` flag (false: a gentle rain at half the
  drops, no lightning) and `Snowstorm_effect` a `blizzard` flag (its `gale()` is 1). Both default to the stock
  behaviour, and only the test build's dev script uses them.

## Data

`hd_lights.txt` rows, in `[bg]` and `[si]` (bundled `data/hd_lights.txt`, or `<PATCH>/hd_lights.txt`):

```
climate        history_hours=360                 # game hours of weather the ground remembers
weather_region x y r wet storm fog cold gloom dry mild
```

- `x y r`: the region's middle and size in tiles. Its weight is 1 inside half the radius, falling smoothly to 0 at `r`.
- `wet`, `storm`, `fog`: added to the cloud and rain, thunder, and fog.
- `cold`: degrees colder. `mild`: degrees warmer in winter.
- `gloom`: the cloud never thinner than this. `dry`: 1 means no rain or snow, and warmer.

The values are the reference's `bg_regions[]` (31 rows) and `si_regions[]` (12 rows), copied unchanged. With no
`weather_region` rows the weather is the same everywhere. A row that can't be read is logged with its line and skipped.
The year's first day and the sun's swing come from the existing `calendar` row. No config key is new: the weather
follows `video/hd_weather` and `video/hd_seasons`, the reference's keys.

Dev script commands (test build only, `RELIT_CAPTURE_SHIM`): `weather rain|storm|snow|blizzard|fog|lightning|clear|auto`,
`wetness`, `snowcover`, `ice`, `gale`, `overcast`, `sea`, `date <season> <day>`, `climate`, `fx`.

## Checks

The checks ran on SINGULARITY (RTX 5080, Vulkan, hidden window), against Britannia Relit v0.2.1's shim build. The
harness is `tools/sir/relit-scenes`.

- **Unit tests.** `relit_climate_test` compares 82 samples and 82 grounds, for both games, with the unmodified v0.2.1
  `climate.cc` built on the PC (tolerance 1e-5, ground 1e-4). `relit_data_test` covers the new rows.
- **Weather golden** (`golden-v021-p2.tsv`, 133 runs). It holds 17 fixed scenes and 12 calendar scenes:
  - Fixed: Yew and Skara Brae in snow and in a blizzard, Britain and Paws in rain and in a storm, the Fens in rain, the
    river ford dry and wet, the mill stream, frost puddles in Britain, and in Serpent Isle Monitor in snow, the Ice
    Plains, Gorlab swamp in rain and Fawn in rain.
  - Calendar: Yew, Britain, the Fens, Skara Brae, Monitor and Gorlab on autumn 3 and winter 5.
  - Times are 12:00, 18:30 and 23:00 at 960x600, and 12:00 and 23:00 at 1920x1080, with skip mask 2 and the sea
    simulation off.
- **Reference noise.** Of three reference captures, two are byte-identical in all 133 runs. The third differs in one
  run, by a breath puff (air only, so masked for phase 2).
- **Black Gate.** 97 of 97 runs pass L1, L2 and L3.
- **Serpent Isle.** As shipped, 0 of 36 runs pass. Every difference is one the M3 report already accepted: the
  `@overlay` rows, our base's SI light fixes, and the bark text at Fawn. With their rows alone and their SI
  `shape_info.txt`, 31 of 36 pass, and the 5 Fawn runs differ only at L3, by the bark.
- **Phase 1 regression.**
  - Skip mask 3 against `v021-noterrain`: 208 of 208 runs pass.
  - The walking scene: 15 of 16 pass. The base build fails the same run the same way, from a walker's light.
  - Serpent Isle: 16 of 55 pass, as in M3.
  - Skip mask 2, water on, against a reference capture of the same runs: 112 of 112 pass.
  - Seasons on (`hd_terrain=0` only): 27 of 28 pass. The walking scene at 12:00 differs because the thunder in a storm
    draws on the game's `rand()`.
- **Stock unchanged.** With Relit off, the base build (3e4dd004d) and this branch give byte-identical screenshots on
  trinsic-day, trinsic-night-still and britain-bakery, 2 runs each. The four fallbacks each log `RELIT: fallback`.

## Timings

The timings were taken on the RTX 5080 on 17 Dec, with the same method as phase 1.
- Tool: `bench-5080.sh`, mode `p2` (skip mask 2, sea off), `hd_terrain=0,hd_seasons=no`.
- Frames: 120 warm-up and 600 measured, two repeats a build, both builds shim builds with the shim variables unset.
- Timing: the corrected work time per frame (logic, paint, lights and present; a paint value held over from the frame
  before counts 0), in ms.

| Scene | Res | p50 ref | p50 ours | p95 ref | p95 ours | mean ref | mean ours | p95 pair mean ref / ours | mean pair mean ref / ours | Rule |
|---|---|---|---|---|---|---|---|---|---|---|
| Yew snow | 1080p | 29.52/29.55 | 10.57/10.58 | 30.52/30.63 | 30.05/30.09 | 29.71/29.78 | 19.45/19.53 | 30.57 / 30.07 | 29.75 / 19.49 | ok |
| Yew snow | 1440p | 66.31/66.46 | 66.44/66.27 | 67.66/68.20 | 67.86/67.95 | 65.80/71.54 | 63.34/61.76 | 67.93 / 67.91 | 68.67 / 62.55 | ok |
| Britain rain | 1080p | 8.60/8.43 | 7.62/7.47 | 11.96/11.15 | 11.06/10.70 | 9.55/9.00 | 8.78/8.27 | 11.55 / 10.88 | 9.28 / 8.52 | ok |
| Britain rain | 1440p | 15.52/15.13 | 12.80/12.80 | 21.95/20.20 | 22.98/17.88 | 16.96/16.29 | 15.58/14.99 | 21.07 / 20.43 | 16.62 / 15.29 | ok |
| River ford (wet) | 1080p | 25.55/25.44 | 7.88/7.88 | 26.79/26.66 | 9.30/9.30 | 25.63/25.49 | 8.22/8.22 | 26.73 / 9.30 | 25.56 / 8.22 | ok |
| River ford (wet) | 1440p | 57.37/57.95 | 13.76/13.98 | 60.62/60.35 | 19.15/19.38 | 54.44/54.58 | 15.54/15.57 | 60.48 / 19.27 | 54.51 / 15.55 | ok |
| Fens rain | 1080p | 8.38/8.88 | 7.68/7.53 | 21.78/21.89 | 22.43/22.26 | 11.32/11.95 | 9.90/9.68 | 21.84 / 22.34 | 11.63 / 9.79 | p95 +0.51 ms |
| Fens rain | 1440p | 35.18/30.05 | 12.85/12.47 | 53.88/45.97 | 48.03/47.06 | 35.42/30.99 | 20.27/19.17 | 49.92 / 47.55 | 33.20 / 19.72 | ok |
| Monitor snow (SI) | 1080p | 9.69/9.14 | 7.87/7.92 | 33.64/15.32 | 10.57/12.17 | 12.65/9.87 | 8.69/8.68 | 24.48 / 11.37 | 11.26 / 8.68 | ok |
| Monitor snow (SI) | 1440p | 15.43/15.35 | 12.59/12.54 | 57.62/51.53 | 15.78/15.42 | 22.88/21.89 | 13.98/13.71 | 54.58 / 15.60 | 22.38 / 13.85 | ok |

- **Rule.** Our p95 and mean are at or below the reference's in 9 of 10 pairs.
- **Fens in rain at 1080p.** Our p95 is 0.5 ms over (mean 1.8 ms under). The base build without phase 2 is over by
  more (22.2 and 23.6 ms), because the trees' dirty area there spans the whole view width.
- **Our river ford 1080p r1.** That run was spoiled (95 frames), so its r2 is shown twice.
- **Changes for speed in this phase** (Relit only):
  - the unseen CPU rain and snow drops are neither painted nor marked dirty;
  - a large dirty area is painted apart from the small ones far from it.

## Limits

- The air pass (falling rain and snow, breath, fireflies) is not in phase 2, so the weather shows on the ground and
  in the light but nothing falls. Breath is masked in the phase 2 comparisons.
- The sea simulation is off (the analytic surf shows); it is phase 3.
- No terrain raise (`hd_terrain=0`).
- Whether thunder strikes in a storm depends on the game's `rand()` order, which differs from the reference's when
  NPCs walk.
- Serpent Isle keeps our base's light fixes and the overlay rows, so its frames differ from the reference's where those
  rows apply.

## What is next

Phase 3 (the sea simulation, wakes, ships), phase 4 (the air, and our CPU rain and clouds off in Relit mode), then the
Serpent Isle preview with forced weather.

## Credit

`climate.cc` and `climate.h` (the weather, the ground, the regions), the weather parts of `gamerend.cc`
(`update_lighting`, the drips) and `devscript.cc`, and the shaders are Britannia Relit's work (Britannia Relit
<britannia.relit@gmail.com>, v0.2.1 14347067c), used under GPL-2.0-or-later. Files keep their headers. Our changes are
marked `changed from v0.2.1`, and the commits carry a `Co-authored-by` trailer. Credit is also in `AUTHORS`.
