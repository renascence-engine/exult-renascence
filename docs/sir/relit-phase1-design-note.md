# Relit phase 1: line-by-line design note (shaders and feeders)

Source read: Britannia Relit `f2fdb21` (read-only clone `/tmp/relit-inv/br`). Plan: `full-analysis.md` 3.2-3.7, 3.11, 3.12, 6.1, 6.2. Line numbers are the reference's. "Port" means our `imagewin/relit/` module. Black Gate is BG, Serpent Isle is SI.

Phase 1 runs with weather, sea and air off. Uniforms for them stay in the blocks at their defaults (0) so the packing is byte-identical to the reference.

## 0. Uniform blocks (`frame.glsl`)

| Block | Lines | Contents | Note |
|---|---|---|---|
| `Frame` (set 3, b0) | 38-133 | `tex_size` (xy size, **z time**, w view), `sun_dir`, `sun_color`, `sky`, `bounce` (w = light count), `pass`, `view_rect`, `effects`, `grade_*`, `env`, `env2` (zw = world origin of texel 0), `roofs`, `fx0-2`, `moon2_*`, `day_info`, `look`, rest | Copy the std140 layout verbatim. Sections not used in phase 1 are zero-filled. |
| `Lights` (b1) | 135-142 | per light 3 vec4: pos+radius; colour+flicker (**w < 0 means no shadow, flicker = -1 - w**); own box half_x, half_y, z_min, z_max | `MAX_LIGHTS` 64 (frame.glsl:22), 14 shadowed (4 passes: 2+4+4+4). `lightrender.cc:96` `max_lights` must match. |
| `Scene` (b2), `Prints` (b3) | 143-178 | leaves, walkers, drips, carpets, dragons, wakes; prints, **openings (32 x 2 vec4)** | Only `openings` is live in phase 1. 4 KiB-per-block limit in SDL Vulkan: keep four blocks. |

Plane flags/materials: `frame.glsl:179-204` (FACE_*, UNLIT 4, GROUND 8, ACTOR 16, FLOATING 32, BARE 64, DOOR 128; 14 MAT_*). Helpers all shaders share: `flags_of` 221, `material_of` 225, `normal_of` 250, `world_at` 256 (world = texel + z, z), `roof_size` 994 (roof texture is two stacked maps: rows 0..H-1 roof bytes, H..2H-1 terrain/leaf bytes), `roof_above` 1044, `room_kind` 1061, `roof_over` 1072.

## 1. Shaders

### 1.1 occlusion.frag (125 lines), 4 passes

| | |
|---|---|
| Reads | `u_gbuf` b1, `u_nbuf` b2, `u_ceil` b3, `u_roof` b4 (lines 29-32). Includes `trace.glsl` with `HAS_NBUF`. |
| Writes | RGBA8 at game size. Pass 0 (`pass.x == 0`): R sun/Trammel visibility, G contact shadow (`contact_shadow` 63-86), B and A lights 0, 1. Passes 1-3: lights `first..first+3`. UNLIT texels write 1.0 (line 94). |
| Frame fields | `sun_dir.xyzw` (w = shadow ray length), `sun_color.w` (strength; 0 skips the sun trace, line 109), `pass.x` first light, `pass.y` contact strength, `bounce.w` light count, `roofs.z` and `roofs.w` (inside, lift), `env2.zw` (world origin), `lights[]` (`light_visibility` 40-58), terrain flag `u_roof` texel (0, H).g (`terrain_raised` 1023). |
| BG numbers to data | Sun softness 0.025 (line 110), light disc `clamp(radius*0.06, 1.5, 4)` (49), contact: 8 directions x 4 distances `2+2s²` units, `0.22` fall-off (68-80), self-offset 1.0 unit (101). Generic, keep as constants. |
| Parity risks | **No clock, no random.** The 4x4 Bayer pattern is fixed to world coordinates (`disc_point`, trace.glsl:57), which depends on `env2.zw` being identical (integer world origin). Float order of `trace` steps; driver differences in `cos/sin` of `i * 2.3999632` (exact only to a few ulp; compare with a tolerance of 1-2 on RGBA8). |

### 1.2 trace.glsl (401 lines)

| | |
|---|---|
| Reads | `u_gbuf`, `u_nbuf` (`HAS_NBUF`), `u_ceil` (`HAS_CEILING`), `u_roof` (`HAS_ROOFS`; always on in occlusion, ao, lighting). |
| Functions | `disc_point` 57; `leaf_gaps` 71 (**uses `tex_size.z` time and wind**: leaves stir); `solid_off_view` 83 (roof map bytes 2-3 as per-lift bitmask for off-screen solids; leaf map at rows +H); `solid_at` 110; `solid_in` 185; `figures_visibility` 215 (people as capsules from `walkers`; zero in phase 1 unless the `walkers` block is filled, see below); `carpets_visibility` 308; `trace` 349 (step = 1 / texel-per-unit, at most 400 steps). |
| Globals set by callers | `trace_from`, `trace_from_person`, `trace_skip_ceiling`, `from_under_roof`, `trace_off_view`, `hit_foliage`, `hit_person`, `hit_surface`. |
| Frame fields | `roofs.xy` (tile origin of roof map), `roofs.z`, `env2.zw`, `tex_size.z` (leaves), `winter.x`/wind (leaves) via `wind()` 387, `walkers[]`, `carpets[]`. |
| BG numbers to data | Foliage = normal-plane kind 12 (line 175); 144 = 12² (84) skip radius; ceiling tolerances -3 and +0.5 (157). The kind numbers are the plane format, not BG content. |
| Parity risks | `leaf_gaps` depends on the shader clock (`tex_size.z`) and wind. With a frozen clock the harness is exact; with a live one shadows under trees differ per frame. `walkers` must be fed identically (phase 1: people shade as capsules, so `walkers` is needed for correct shadows even though wading/footprints are phase 2). **Decision for the plan:** phase 1 fills `walkers` positions, radius and height only. |

### 1.3 blur.frag (56 lines), 4 passes

Reads `u_occlusion`, `u_gbuf`, `u_nbuf` (26-28). Writes RGBA8, 5x5 weights `exp(-0.3 (dx²+dy²)) * exp(-0.4 |dz|) * max(n·n0,0)^8`, UNLIT must match (41-43). No uniforms beyond `tex_size`. No clock, no random. Risk: `pow` on a zero base is fine (max applied); texel clamp at borders must match (`clamp(texel + d, 0, size-1)`), so the port's margin must equal theirs.

### 1.4 ao.frag (114 lines) and ao_blur (blur.frag again)

| | |
|---|---|
| Reads | `u_gbuf`, `u_nbuf`, `u_ceil`, `u_roof` (32-35). |
| Writes | R = openness (16 samples, 48-unit reach, `SAMPLES` 43, `REACH` 44), G = Felucca visibility (`moon2` 104-111), B, A = 1. UNLIT writes 1.0. |
| Frame fields | `fx2.w` (AO strength; 0 skips the loop, line 87 -> `Light_frame::ao` 393, 1.2 default), `moon2_color.w`, `moon2_dir`, `env2.zw`, `roofs.*`. |
| BG numbers | Golden angle, 0.618 stride, `mix(0.1,1,t²)` reach: constants. None BG-specific. |
| Parity risks | Same Bayer world pattern. Skipped entirely if `frame.ao == 0` and Felucca is dark (full-analysis 3.2): the harness must dump "pass skipped" explicitly, or a missing target looks like a diff. |

### 1.5 mask.frag (97 lines)

| | |
|---|---|
| Reads | `u_gbuf`, `u_index`, `u_palette` (33-35). |
| Writes | R = water (1), swamp (0.7), none (0); B channel marks raised water as magenta, standing things as green (lines 71-76). UNLIT writes (0,1,0,1). |
| Frame fields | `sky_extra.y` (0 = old water: writes 0, line 53; default 1), nothing else. |
| BG numbers | `is_water(material, albedo)` `frame.glsl:622` and `water_twinkle` 628 test **BG palette colours** (blue ranges). SI's palette differs: **move the water colour test to data (palette index sets per game).** Ring radii 1.5, 2.5, 12 (lines 60-91) are constants. |
| Parity risks | Reads the **live** palette row 0 (day colours) so palette hooks must upload the same bytes (section 2.8). No clock. |

### 1.6 glow.frag (63 lines)

Reads `u_index`, `u_gbuf`, `u_nbuf`, `u_palette`, `u_fx`, `u_mask` (26-31). Writes RGBA16F at half size: average of the 2x2 game texels of `emission()` (`frame.glsl:421`), effects layer x 2.2 (line 45), and a water-glitter haze 0.25 (53-60) which uses `env2.zw`, `swell_slope`/`chop_slope` (536, 557) with `tex_size.z` as **time**, `sun_dir`, `moon2_dir`. Frame fields: `tex_size.z`, `sun_*`, `moon2_*`, `env2.zw`. Parity risks: the haze term is **clock-dependent** (frozen clock needed), and only appears where the mask is water (BG water, SI water too, once the colour test is data). `emission()` thresholds (smoothstep 0.4-0.8 bright, 0.12-0.3 chroma; lines 421-440) are art tuning, keep.

### 1.7 bloom.frag (36 lines), 4 passes

`u_source` only (26). 5 linear taps (offsets 1.3846154 and 3.2307692, weights 0.2270270, 0.3162162, 0.0702703), step `pass.zw`. Passes: across and down at 1/2 size, then 1/4 size. **Uses the linear sampler** (full-analysis 3.2): the port must bind a linear/clamp sampler for these targets, nearest elsewhere. Driver risk: bilinear weights are implementation-defined to about 1/256 on some drivers; compare with a tolerance.

### 1.8 lighting.frag (1496 lines), the biggest item

| | |
|---|---|
| Reads (22-48) | `u_index` b1, `u_gbuf` b2, `u_nbuf` b3, `u_palette` b4 (row 0 day colours, row 1 live palette), `u_occ0-3` b5-8, `u_fx` b9, `u_mask` b10, `u_glass` b11, `u_ceil` b12, `u_roof` b13, `u_prints` b14, `u_ao` b15. Binds 15 textures. |
| Writes | Linear RGBA16F at screen size (line 526 `show()`, 531). `tex_size.w` selects debug views (`VIEW_*`, 489-560): original, height, normals, glow, grounded, terrain, lit, occlusion, contact, ao. |
| Key flow | `main` 483; index/albedo 485-487; ambient `sky`/`bounce` x contact x (1 - enclosed) 1051-1075; roof-map sky-light gating (`env.x`, `roofs.z`) 1072+; light loop 1215-1250 (falloff `frame.glsl:441`, diffuse, flicker line 1236, shadow `light_vis(i, occ)`); sun/moon key; windows glow (kind 1); materials; at the end rim, wetness, snow, mist (phase 2-4 terms, zero in phase 1). |
| Frame fields (phase 1) | `sky`, `bounce` (+w count), `sun_dir/color`, `moon2_*`, `day_info`, `haze`, `fx0-2`, `fx2.w` (ao), `env.x` dungeon, `env.w` cave ceiling, `roofs.*`, `env2.zw`, `extra.x` ether, `lights[]`, `openings[]`, `look`, `sky.w` fade. |
| Terms that must be zero or default in phase 1 | `weather.*`, `winter.*`, `sky_extra.x/z/w`, `counts.*`, `river_info.w`, `sea*`, `breath_info`. If any is non-zero the output moves away from the reference's `skippass` scenes. |
| BG numbers to data | Palette-colour tests in `peak_snow_of` 466, `gold_of` 497, `water_twinkle` 628, `is_water` 622 (BG colours); lit-window colour `(1.0, 0.74, 0.47)` (emission, frame.glsl:431); leaf and moss colours (lighting.frag:762-764); cave crystal and rock tints. For SI: move the colour tests to per-game data (index sets from `hd_lights.txt`), keep the art constants. |
| Parity risks | **Clock:** `time = tex_size.z` (649) drives light flicker (1236: `sin(time*9 + i*1.7)`), canopy sway (227), seep (291), twinkle (1177), crystals (437). **Random:** `hash12` (frame.glsl:458) is a pure function, so reproducible; no texture noise. **Driver:** `pow`, `sin` of large arguments (`time * 23`) lose precision differently per driver; freeze `time` at a small value in the harness. |

### 1.9 post.frag (244 lines)

| | |
|---|---|
| Reads | `u_lit` b0, `u_bloom1` b1, `u_bloom2` b2, `u_gbuf` b3 (3D), `u_lut` b4 (sampler3D), `u_roof` b5 (24-29). |
| Writes | sRGB window colour. `finish()` 143: tilt-shift 12-tap disc (radius `effects.y * effects.w / 768 * edge²`), bloom `u_bloom1*0.6 + u_bloom2*0.9` x `effects.x`, `depth_cues` (hills: skipped when `depth_cue.x == 0 && depth_cue.y == 0`), `tonemap` (410), grade (`grade_dark/light`), `to_srgb`, contrast, vignette (`effects.z`), LUT (`look.x` strength, `look.y` size, 3D lookup at texel centres), `* sky.w` fade. `main` 231: 3D glasses only if `fx2.z > 0` (phase 5). |
| Defaults | tilt level 2 = 2.5, vignette 2 = 0.3, bloom 2 = 1.6 (`lightrender.cc` `set_levels` 520+: `blooms {0, 0.8, 1.6, 2.6}`, `tilts {0, 1.2, 2.5, 4}`, `vignettes {0, .15, .3, .5}`). |
| BG numbers | None. Grade tints come from config/data. |
| Parity risks | Tilt-shift reads `u_lit` with bilinear; LUT `texture(u_lut)` is trilinear (driver-dependent rounding). No clock in `finish`. `depth_cue2.x` in the reference is eased over wall-clock time (`lightrender.cc:1535`, `mean_z` static) but is unused while `depth_cue = 0`. |

### 1.10 frame.glsl, the rest

`daylight()` 287 = `smoothstep(0.2, 1.2, day_info.x)`; `key_light()` 294, `key_dir()` 298; `light_flicker` / `light_shadows` 317-324; `falloff` 441 (`k = 0.2 * radius`, 1.4 gain); `tonemap` 410 (knee 0.75); `to_linear` / `to_srgb` use pow 2.2/(1/2.2) (not the sRGB curve, copy exactly). `emission` 421. `hash11`, `hash12` 451, 458 are pure.

## 2. Feeders (game side)

### 2.1 `Gbuf_stamp::stamp` (`gbuffer.h:246-322`) and `stamp_pane` 197

| | |
|---|---|
| Inputs | Box (`xa..xb`, `ya..yb`, `za..zb`), `flags`, `material`, `bevel`, `snap_top`, `joined_*`, `shoulder_*`, `glow`, `glow_kind`, `glow_min_e`, `pane_glow`, `ripple*`. |
| Outputs | `g[i]` = `pack(tf, tb, flags|face, material)` (R leave Z, G enter Z, B flags, A material), `nrm[i]` = `pack_normal(wE, wS, wT) | glow<<16 | kind<<24`. |
| Rules | Face = first of top (`zb`), east (`xb - sx`), south (`yb - y`) to be hit; clamp to box; bevel weight `(1 - d/bevel)²`, `inv = 1/max(bevel, 0.5)`; `snap_top`: all top, shoulder slope `tan(1.1 * sqrt(depth/h))`. |
| BG numbers | None (pure geometry). |
| Parity risks | Integer-exact except bevel weights and `ripple_normal` (`cos`). Bevel float rounding into 8-bit normals: compare the plane **bit-exactly** and fail on any difference, since the port will copy the same code. `ripple` uses the carpet wave state, which is clock-fed (phase 5; keep zero). |

### 2.2 `Object_stamp` (`gamerend.cc:387-583`)

| | |
|---|---|
| Inputs | `Shape_info` 3D size (`get_3d_xtiles/ytiles/height`), `is_water`, `is_door`, `Hd_object_table` (`material`, `lit_height`, `is_bare`, light rows, dusted/laden/joined/flat), `Terrain::under_object` (zero while terrain is off), shore recolour tables 6290-6330, `Range_at` cache (463, 530), `Floor_top_at`. |
| Outputs | A `Gbuf_stamp` set around `obj->paint()` (`paint_one`, `paint_chunk_flat_rles`). |
| BG numbers to data | Bevel table by material (2.5, 0, `max(0.75*largest side, 4)`, 3 for roofs) is art tuning: keep as constants, one table. `glow = min(24 + 3*brightness, 40)` and window glow 20/22: constants. Shape/frame to material and light rows: **all in `hd_lights.txt`** (194 materials in `[bg]`). `Sandy_colours()` / `Grassy_colours()` are **BG palette indices** (shore recolour): move to per-game data. |
| Parity risks | `Range_at` caches 3 s per chunk with `SDL_GetTicks()` (463, 530): same result as long as the map does not change; with a frozen harness clock it never expires. Order of `paint()` calls must match (overdraw decides each pixel). |

### 2.3 `Game_window::update_lighting` (`gamerend.cc:5587-5700+`) -> `Light_frame::get()`

| Step | Fields set (lightrender.h line) | Source | Port notes |
|---|---|---|---|
| Enable | `enabled` 230, `original` 231 | `win->has_hd_lighting()` and a main actor | Port: Relit mode switch. |
| Clock | `hour` 235 = hour + (minute + ticks/ticks_per_minute)/60; `cloud_time` 236 | `clock->get_hour/minute/ticks`, `Sleep_lapse` | **Game clock, not wall clock.** Harness pins the game clock. |
| Sun | `day_length` 239, `sun_peak` 240 | `Climate::sun_for` (climate.cc:352) or fallback 16/62 | See 2.6. |
| Moons | `moon_phase[2]` 457, `lunar_day_held` 458 | `Climate::moons_for` (climate.cc:373) | See 2.6. |
| View | `world_x/y` 254-255 = `scrolltx*8 + lo` | scroll | Becomes `env2.zw` in the uniform. |
| Roof map | `roof_map` 275 (192x160x4, 268-273), `leaf_map` 282, `roof_tx/ty` 296-297, `avatar_lift` 298, `inside` 300 | margin 24 tiles (5600), `Map_chunk::is_roof(ix, iy, lift)` clamped to 255, `Solids_of(map, cx, cy, now, skip_lift)` for bytes 2-3, `off_view_solids` 274 | Rebuilt when lift changes, view moves >= W/2, or a chunk was newly read; otherwise a few rows per frame (`next_row` static, 5620). |
| Rooms | bytes marked 128 (room) and 64 (room wall) in roof byte 1 | later in the function | Needed for phase 1 `room_kind` (frame.glsl:1061) only through `lighting.frag` indoor gating. |
| Terrain | `terrain_map` 287, `terrain_raised` 288 | `Terrain::get()` | Zero in phase 1 (terrain is phase 6). |
| Weather | `overcast`, `fog`, `rain`, `snow`, `wetness`, `snow_cover`, `ice`, `gale`, `clouds` | `Climate`, effects | Defaults (0) in phase 1. |
| Lights | `lights` 487, `openings` 499 | `collect_lights` | See 2.4. |

Parity risks: `SDL_GetTicks()` at 5625 feeds the `Solids_of` cache (affects only expiry). `next_row` and the door/`mean_z` statics persist across frames, so **the first frame after a jump differs from the steady state**; the harness captures after N warm-up frames (N fixed, counted in frames, not time). `std::sort` of lights (5497) is **unstable**; ties (same `shadow`, equal `dist2`) order by stdlib. Port with `std::stable_sort` and have the reference built with the same standard library.

### 2.4 `Game_render::collect_lights` (`gamerend.cc:3738-5560`), phase 1 parts only

| Part | Lines | Inputs | Outputs | BG numbers / risks |
|---|---|---|---|---|
| Lights `add()` | 3817-3840 | objects in a chunk-wide margin around the view, `Hd_light` rows, `light_source` brightness, `Object_stamp` box, `Ceiling_lift` | `Point_light` x,y,z, radius, linear rgb x intensity, flicker, own box, shadow | Default torch for shapes with a light but no row. Sorted at 5485. **`Sway_light` (3710-3735) reads `SDL_GetTicks() % 3600000` itself, a second clock besides the shader's.** It moves light positions and radii with the gale, so every frame's `lights[]` differs unless the harness patches this call too. Phase 1 keeps it (gale = 0, `Fx_wind` on: still sways). |
| Party lights | 5476-5484 | `get_party`, `get_light_source` | brightness + 1, x 0.7 | none |
| Windows, home lights | 3824-4065 | `hd_lights.txt` `window`, `daylight`, `shut`, `sunlit` rows; `Fx_indoor` flag | night glow, spill outside | BG shapes come from rows, not C++. `Haunt::Stores` at `get_shapenum() == 1023` (4003) is phase 4. |
| Windows a chunk out while inside | 4066-4086 | `is_main_actor_inside` | extra windows | none |
| Night window glow | 4087-4171 | lit lamp near the window | `Point_light` at the window | none |
| Openings | 4172-4306 | tiles with walls both sides and roof on one side, sky on the other; `Tile_occupied` | `frame.openings` (`Opening` lightrender.h:181) <= 32 | **Rescanned when the view moves 3 tiles, the lift changes, or every 500 ms (`door_time`, 4192-4196, `SDL_GetTicks`)**. With a frozen clock never refreshes; with a live one refreshes at a time the reference does not share. |
| Daylight through windows | 4307-4393 | window rows | openings with `daylight` share (1 open, less shut) | none |
| Sunbeams | 4394-4537 | `lf.sun_direction`, `key_lights`, `overcast`, `rain`, moons | three pools per window; sun gain `2.4 * sunshine * smoothstep(.2,.3) * smoothstep(6,8, elevation)` (4410-4412) | Constants only. Calls into `Light_frame` (2.5). |
| Magic things | 4538-4581 | `magic` rows | small coloured lights | rows |
| Dungeon / cave daylight shafts | 5333-5382 | map flats `get_shapenum() == 48 || == 12` as "solid rock" (5354); `5905: == 48 && frame < 4` = starry void count | cave ceiling and ether | **Hard-coded BG flat shapes 48 and 12.** Move to `hd_lights.txt` (`material <shape> void/cave` rows exist) and read via `Hd_object_table`. |
| Wisps, walkers, smoke, effects, drips, fountains | 4590-5470 | | | Not phase 1 (walkers excepted, 1.2). The wisp RNG is a `static uint32 rng = 0x9e3779b9` xorshift (4616) with `SDL_GetTicks` timing; wildlife uses `random01` (2642, 3078) with wall-clock `next_fish`. Keep off in phase 1 (`Fx_wildlife` off in the harness). |

### 2.5 `compute_sky` (`lightrender.cc:246-405`) and `Light_frame::sun_direction` (413) / `moon_direction` (437) / `moon_light` (452) / `key_lights` (470)

| | |
|---|---|
| Inputs | `hour`, `day_length`, `sun_peak`, `moon_phase[2]`, `overcast`, `fog`, `rain`, `dungeon`, `light_spell`, `flash`, `palette`, `fade`, `on(Fx_moons)`, `still_moon`, `moon_gains`, `moon_colours`. |
| Outputs | `u.sky`, `bounce`, `haze`, `sun_dir.w`/`sun_color`, `moon2_*`, `day_info`, `moon_disc/tint`. |
| BG numbers to data | **Moon peaks {60, 46} degrees (line 440), moon gains {0.24, 0.12}, colours (`moon_colours`), noon/sunset sun colours (1, .95, .86) and (1, .48, .20) (474-475), gain 2.6, day/night sky and bounce colours (248-251), moon anchor `13 + 24p` (443), still moon (-0.35, 0.55, 0.76) (487-489), lightning is palette **10** (`f.palette == 10`, compute_sky), cave sky colours.** Put them in a per-game `sky` data block (SI keeps BG's values until we author different ones). |
| Parity risks | No clock beyond `hour`. `std::fmod` with `+48` / `+84` offsets, `sin` of float: same libm on the PC. `smoothstep` helper must match (`x*x*(3-2x)` after clamp). |

### 2.6 `Climate::sun_for` / `moons_for` (`climate.cc:352-390`)

| | |
|---|---|
| Inputs | `clock->get_total_minutes()` (+ ticks fraction for moons), `start_day`, `year_days`, `held_dom`. |
| Outputs | `day_length = 13.5 + 4.25 cos(tau (doy/year_days - 0.375))`, `peak = 47 + 17 cos(...)`; moon phases `fmod((from + on*t)/8, 1)`. |
| BG numbers to data | **13.5, 4.25, 47, 17, 0.375** (summer peak day), `year_days`, `start_day`, Felucca table `{0,1,1,2,2,3,3,4,5,5,6,6,7,7}` (14 days), Trammel `(dom+8) % 9 - 1` (8 days of 9), `lunar_day()`, phase names (cities). Fallback without `Climate::active()`: 16 h and 62 degrees. SI uses the same calendar through its own `Game_clock`; the table moves to data with a per-game switch. |
| Parity risks | `Climate::active()` follows the `seasons` option (lightrender.h:418, default on). **Both runs must set it the same**. The lightning code in the same file (`climate.cc:345`) calls `std::rand()` (storms only, phase 2). |

### 2.7 `hd_lights.txt` loader (`hdlights.cc:98-440`, `Hd_object_table::load`)

| | |
|---|---|
| Inputs | `get_data_file_path("hd_lights.txt")` (bundled), `Game::get_game_type()`, number of shapes (`shapes.get_num_shapes()`). Rows after `[bg]` for BG/FoV, `[si]` for SI. |
| Outputs | Arrays per shape: `lights`, `materials`, `frame_materials`, `hidden`, `swarm`, `sway`, `dragon`, `sunlit`, `fountain`, `dusty`, `bare`, `joined`, `flat`, `dunes`, `paved`, `lit_heights`, `surf`, `dusted`, `laden`, `glass`, `gold`, `daylight`, `shut`, `smoke`, `hearth`, `open_fire`; `sprite_lights`, `windows`, `solid_shades`, `daylight_frames`, `rivers`, `magics`. |
| BG numbers | The file itself (599 lines: 593 `[bg]`, 6 `[si]`). A missing file logs `Lighting: can't read '<path>'; using default lights` and runs with defaults (every light shape = torch, materials solid). |
| Port plan | Same row syntax (so BG file is copied unchanged under its licence). Our data folder rule: the mod's `<PATCH>/hd_lights.txt` overrides the bundled one (existing patch-folder mechanism). Add rows by section; do not invent a second format. |
| Parity risks | None at runtime. Load order of sections does not matter. Reloaded only if the game type changes, so the harness runs one game per process. |

### 2.8 Palette hooks (`palette.cc:421-448`, `Palette::update_lighting(fade)`)

Inputs: `PALETTES_FLX` / `PATCH_PALETTES` entry `PALETTE_DAY` (768 bytes, or 1536 doubled; first half taken), `max_val`, `brightness`, `lighting_number()` (palette.h:69), the live palette (row 1 of `u_palette`), `fade`. Outputs: `win->set_albedo_palette(day, max_val, brightness)`, `frame.palette`, `frame.fade` (-> `sky.w`). Also `newpal->lighting_palette` during fades (606). BG numbers: **the palette numbers (10 = lightning) and which palette is "day"** are BG's `palettes.flx` ordering; SI's `palettes.flx` has other numbers, so the "lightning" and "night" palette ids go to data. Parity risk: the live palette (row 1) changes during fades and cycling (water, fire), driven by `SDL_GetTicks` (palette.cc:457-540); the harness must hold the palette cycle still (freeze and dump).

### 2.9 Colour LUT (`colorlut.cc:117-236`, `Light_frame::lut` 341)

Inputs: `config/video/hd_lut` (name or path; `none` clears), `hd_lut_strength` 0-100 (`lightrender.cc:556-562`), `.cube` file from `<DATA>/luts/*.cube` or `<BUNDLE>/luts/` (714-741). Parser: `LUT_3D_SIZE` 2-128 (or 1D), `DOMAIN_MIN/MAX`, `#` comments; error messages on bad row counts. Output: RGBA3D texture (`rgba` size n³ x 4), `look.x = strength`, `look.y = n` (`u_lut`, post b4). BG numbers: none; 12 LUT files in `data/luts/`, two missing build scripts. Parity risk: the parse is deterministic; the 3D sample is trilinear (driver). Default LUT `none`: `look.x = 0`, so the LUT path is off by default.

## 3. Consolidated list of hard-coded BG numbers to move to data in phase 1

| Where | What | Data home |
|---|---|---|
| `climate.cc:352-380` | Day length 13.5/4.25, peak 47/17, `year_days`, `start_day`, moon phase tables, city names | per-game calendar block |
| `lightrender.cc:246-260, 437-490` | Sky/bounce colours, noon/sunset sun colours, sun gain 2.6, moon peaks/gains/colours, still moon dir, lightning palette 10 | per-game sky block |
| `gamerend.cc:5354, 5905` | Flat shapes 48 and 12 (solid rock, void stars) | `material` rows in `hd_lights.txt` |
| `gamerend.cc:6290-6330` | `Sandy_colours()`, `Grassy_colours()` palette indices | per-game palette sets |
| `frame.glsl:622-628, 466, 497`; `lighting.frag:762-764` | Palette-colour tests for water, snow, gold; leaf colours | per-game palette sets, shader constants stay |
| `palette.cc:421+` | Palette numbers (day, lightning) | per-game palette block |
| `gamerend.cc:3485-3690, 4003, 5052-5053` | Wildlife and haunt shape numbers (493, 509, 517, 498, 495, 521, 1023, 415, 719, 741) | Not phase 1; phase 4/5 data |

## 4. Parity risks for the harness (clock, randomness, driver)

| Source | Where | Effect | Handling |
|---|---|---|---|
| Shader clock `tex_size.z` | `lightrender.cc:1495` (`SDL_GetTicks() - start_ticks`, `start_ticks` 875) | Flicker, leaf gaps, canopy sway, seep, twinkle, glitter haze | Fixed constant in the capture shim and the port's test hook. Small value (< 100 s) so large-argument `sin` agrees across drivers. |
| Second clock in `Sway_light` | `gamerend.cc:3715` | Light positions and brightness per frame | Patch the same call in the reference shim; port reads one injected clock. |
| Door rescan 500 ms; `Range_at` 3 s; wisp and fish timers; `mean_z` easing; palette cycle (20 ms) | `gamerend.cc:4192, 463, 530, 4616, 2669`; `lightrender.cc:1535`; `palette.cc:457` | State that depends on wall time | One injected `SDL_GetTicks` for both builds (the shim is the single clock source), or warm-up of N frames then capture. |
| Static state | `next_row` (roof rows), `door_key`, `mean_z`, `ws`, `rng` | First frame after a jump differs from steady state | Capture after a fixed frame count. |
| Randomness | `std::rand()` `climate.cc:345-347` (lightning), xorshift `rng` 4616, `random01` 2642, 3078; shaders use only `hash11/12` (pure) | Weather, wildlife only | Phase 1: off. Seed both builds the same anyway (`srand` fixed). |
| Light order | `std::sort` 5497 | Tie order = stdlib | Use `std::stable_sort`; build both with the same standard library. |
| Driver | Vulkan on the 5080 (reference) vs port | `sin/cos/pow` precision; bilinear and trilinear rounding in bloom, tilt-shift, LUT; texelFetch exact | Compare the RGBA8 planes (stamp output, occlusion) with a tolerance of 0-2 per channel; the G-buffer bit-exact; the final frame by PSNR and per-pixel max with an agreed threshold from the noise-floor run (`phase0/noise-floor.md`). |
| Pass skipping | AO (`ao == 0` and Felucca dark); sea/air/water skipped via `skippass` dev command | Missing targets | Dump an explicit "skipped" marker per pass. |
| Resolution and margin | `light_margin`, `roofs` origin, `view_rect` | Border texels differ if the margin differs | Same margin and view rect values in both builds. |
| Config | `seasons` (418), `ao_level` (392), `quality` (439), `bloom/tilt/vignette_level`, `Fx_*` flags | Different scene | Harness writes one explicit scratch config for both; never `~/Library/Preferences/exult.cfg`. |

## 5. Findings

1. The shader inputs for phase 1 are `Frame`, `Lights` and `Prints` blocks plus 15 textures. Only the `Frame` fields listed in 1.1-1.9 need real values. The rest must be exactly 0.
2. Two independent wall clocks (`tex_size.z`, `Sway_light`) plus the 500 ms door rescan make the reference non-deterministic. The harness needs one injected clock for both builds.
3. The BG-only data in phase 1 is small: calendar and moon tables, sky colours, flats 48 and 12, shore colour sets and palette ids. All move to per-game data blocks. `hd_lights.txt` already carries the shape rows.
4. `trace.glsl` needs `walkers` fed in phase 1, because people cast capsule shadows. This changes the full-analysis 6.2 split slightly (walkers' position only, no wading).
5. Light order uses an unstable `std::sort`. Use `std::stable_sort` in the port and the same standard library on both sides.
