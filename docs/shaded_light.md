# Shaded light
How the shaded light renderer works, why it works that way, and what it costs.
It is off by default. With it off, Exult draws and lights the world as it always has.
The code is in [shadedlight.cc](../shadedlight.cc) and [shadedlight.h](../shadedlight.h) (recording, light pass, colour ramps),
[shadedgrid.cc](../shadedgrid.cc) (the occlusion grid) and [shadedweather.cc](../shadedweather.cc) (sky, clouds, fog, lightning).
The data tables are [data/bg/shaded_light.txt](../data/bg/shaded_light.txt) and [data/si/shaded_light.txt](../data/si/shaded_light.txt).
Related notes:
- [shaded-light-fog.md](shaded-light-fog.md): the fog, water and night highlight keys.
- [si-light-data-upstream.md](si-light-data-upstream.md): Serpent Isle light data that needs an upstream fix.

## 1. What it is, and how to turn it on
Exult's own night lighting changes the whole screen's palette. A lamp cannot light only the ground near it, and a wall casts no shadow.
Shaded light lights each pixel on its own. A lamp makes a pool of light that fades with distance, walls and people block it, and the lit colours still come from the game's palettes.
It also does the sun by day, clouds, fog, rain, snow and lightning.

To turn it on, set the key in `exult.cfg`:
```xml
<config><video><shaded_light>
    <enabled>yes</enabled>
</shaded_light></video></config>
```
The old key `config/video/shaded_light` (a plain yes or no) still works as an on switch.
The key is read at start-up, so restart Exult after changing it.
In builds that carry the Options screen rows (the wiring branch, and the SIR Edition), the same keys are under Options, Lighting: Light, Shadows, Colour, Sun and Weather.
The first row there is the on switch. The other rows apply as soon as they change.

With `enabled` off:
- the recorder does not run, and the paint hooks do nothing;
- the clock picks the game's palettes as before, and Light spells and the Helm of Light work as before;
- the occlusion grid is not built (unless `shaded_light_grid` is set), so there is no memory or per-chunk cost.

One way to check this is to run the same save headless with the key off and with the code absent, and compare frames.
That byte-for-byte comparison has not been done yet for this feature (see section 7).

## 2. How it works
A frame goes through these steps. Each step reads plain arrays and writes plain arrays.
1. **Record.** While the map paints, every pixel gets a height and a facing.
2. **Gather lights.** Lights come from the objects in view, the table, and the Light spells.
3. **Trace shadows.** Each light gets a shadow map. The grid adds shadows from walls and roofs.
4. **Light pass.** Every pixel gets a light level from 0 to 31.
5. **Colour.** The level and the pixel's colour go through a ramp, either as a new 8-bit palette index or as a full-colour overlay.
6. **Weather.** Clouds, fog, flashes and drops change the sky share, the level or the overlay.

Units are game pixels unless said otherwise. A tile is 8 px. One lift raises a point 4 px up and 4 px left on the screen, so a point at world position (x, y) and height z shows at (x - z, y - z) in tile-pixel terms.
A height is stored in sixteenths of a lift.

### 2.1 Recording height and facing
The painter calls a listener as it draws each shape (`Shaded_light` is a `Shape_paint_listener`).
For each pixel it writes, `record_spans` stores three things into buffers the size of the draw surface:
- the **height** of the surface at that pixel, worked out from the 3D box of the shape that drew it;
- the **facing**: ground, top, south face, east face, or rounded (section 2.4);
- the **object id** that drew it, so a light does not shadow the lamp that holds it.

Pixels outside the object's projected box are clamped onto the box and flagged.
Roof pieces that meet at a seam are merged into one slab (`merge_roof_seams`), or every roof would show outlines.
Nothing is recorded where nothing was drawn, and those pixels are treated as open ground at the ambient level.
The buffers have the same pitch as the draw surface, with the guard band included.
That layout is on purpose, so they could be uploaded as textures unchanged.

### 2.2 Lights from the table, and the formula
Lights are objects the game already treats as lights: shapes with a `light_data` row in `shape_info.txt`, or with the light flag.
The shaded light table does not make new light sources. It tunes the ones the game has.
Each light, `Shaded_light_entry`, has a radius in tiles, a brightness, a colour, a height and flags.
Every light starts from the formula, where `b` is the shape's `light_data` brightness for that frame (candle 1, torch 5, lamp 7):

| Field | Formula | Candle (b=1) | Torch (b=5) | Lamp (b=7) |
|---|---|---|---|---|
| radius, tiles | 3 + b | 4 | 8 | 10 |
| brightness, % | 50 + 10 b | 60 | 100 | 120 |
| colour | 255 / 214 / 170 | same | same | same |
| height | top of the object's 3D box | same | same | same |

A row in the table can replace any field and leaves the others on the formula. Section 4 has the format.
Carried lights (the Avatar's torch, a party member's lamp) use the same rules and sit at hand height.
A glow is a light that nothing shadows, for things that glow but are not light sources in the game (an orb, a dream crystal).
Glows have their own section in the table. They give no light by day in the open, like lamps.

For one pixel with world position `p`, surface normal `n` and light `l` at distance `d` (3D, in tiles) with radius `R`:
```
falloff   = (1 - d^2 / R^2)^2            0 at the radius
facing    = F + (1 - F) * max(n . l, 0)  F = the facing key (0.5 by default)
lit_l     = intensity_l * falloff * facing * shadow_l
level     = A + (1 - A) * (1 - exp(-brightness * sum(lit_l) / softness))
```
`A` is the ambient level (section 2.6). The Brightness, Radius and Softness sliders scale every light, table rows included.
A row can set the **soft falloff** instead (flag 16), with `t = d^2 / R^2`:
```
falloff   = (1 - t)^3 / (1 + 6 t)        1 at the light, 0 at the radius
```
It has a bright core that eases off like inverse square, then fades out smoothly at the radius. Serpent Isle's street lamps (shape 526) use it at radius 12, where the default curve at radius 10 ended in a visible edge (playtest, 12 Dec). It costs one branch per light and pixel. In an A/B run on Fawn's lit street at 960x600 (full repaint every 8 ticks, 3 runs each, machine load about 4), the light pass took 1.0 to 2.0 ms on average against 2.9 to 3.5 ms before, because the hidden discs no longer add 17 lights of their own.
**Lamp-light sprites.** Serpent Isle's lamp usecode puts a pale disc, shape 440, at the foot of every lit street lamp. It was the game's light pool, and over the shaded pool its hard rim showed. A row with flag 8 (hidden) is not drawn while shaded light relights the world (`Shaded_light::hides`, checked in `Game_render::paint_object`). Shape 440's row is hidden and off, so the lamp's own row lights the street. With shaded light off, or by day when it does not relight, the disc is drawn as before.
A pixel facing away from a light (`n . l <= 0`) gets nothing from it. The light's own object always gets its full intensity.
An area light (flag 1) ignores height and lights surfaces from its own lift to six lifts above it by horizontal distance only.
The level is then quantised to 32 steps, with a 4x4 ordered dither tied to world pixels, so the dither does not crawl when the view scrolls.

### 2.3 Traced soft shadows
Shadow is the share of a light that gets through, `1 - strength * (1 - Ts * Tg)`.
There are two parts, and each can be switched off for testing.
- **Ts, screen-space trace.** For each light on screen, a map holds one value per block of 2 by 2 pixels (`shadow_resolution`, 1, 2 or 4). Each value is found by walking from the receiver towards the light across the recorded height map and adding up the opacity of what stands in the way. The object that holds the light and objects that are very low (clutter) do not count.
- **Tg, grid transmittance.** The occlusion grid (`shadedgrid.cc`) has one cell per tile and lift, built from the chunks' object lists. A cell is opaque if the shape is solid by the rule pathfinding uses, with per-shape overrides for open doors, windows, bars, canopies and roofs. It catches what the screen cannot see, such as the back of a wall.

Not every light gets the full trace. Per screen block the strongest `shadow_lights` (default 4) get the screen trace. The next `shadow_cheap` (default 8) get a cheap walk over the height map. Weaker ones use the grid alone.
Edges are blurred by `shadow_softness` (percent of half a tile) so shadows have a penumbra. Overcast skies soften lamp shadows more.
**Low furniture.** A solid object at most 2 lifts tall (tables, chairs, benches, barrels, desks) with no `shaded_grid` row is marked low in the grid. A light that got the screen-space trace at a pixel skips the low cells in its grid trace, so the furniture is shadowed once, by its silhouette with a penumbra. Before, the grid's tile box and the silhouette were multiplied, which gave a hard-edged shadow shaped like the union of the two. Lights past the screen tier, the sun and lightning still see the low cells. A `shaded_grid` row for a shape takes it out of the rule.
**Wall-mounted lights.** Exult puts a sconce or torch on an east- or south-facing wall in the wall's own tile (on north- and west-facing walls it sits in the room's tile). Traced from inside that solid cell, the light reached the outside through the open side and the room only through a slot. When a light's cell at its height is solid, it is moved 0.75 tile out of the wall, east if the wall runs north-south (cells north and south solid, east open), south if it runs east-west, and for a corner whichever of east or south is open. The light then traces without its object's box. Lights in an open cell are not moved. This needs no table rows: in the BG and SI towns checked, every light it moved was a sconce or wall torch (BG 435 frame 1, SI 965 frames 1 and 2).
**Art drawn over a carried light's bearer.** A mountain's art is much larger than its 3D box, so a figure at the foot of a mountain can stand behind the art while its box sits beside the figure, its east or south face turned towards it. Lit as that box, the art drawn over the figure took the full light of a helm of light or a torch from a tile away, as a pale wedge with the box's edges (playtest, 9 Dec, Monitor's west mountain). What is drawn over the bearer stands between it and the viewer, so the face shown is turned away from the light. `find_covers` therefore looks at the record under each carried light's bearer figure after the paint. Any object recorded over the figure's pixels whose top is above the light (people excepted) gets no light from that light. A bush or fence in front, lower than the light, still takes light on its top, and the ground and the objects beside the bearer are lit as before. The check uses the record, not `Game_object::lt`, because Exult's ordering can call such a mountain behind the figure even though its art is drawn over it. Up to four objects per light are kept, and their hash is part of the levels key, so kept levels never mix two cover sets. Fixed lights are not checked. The regression test is `tools/test/shaded-mountain.sh` in the mod repository.
Hooks in `Map_chunk::add/remove`, `change_frame` and scrolling only mark chunks dirty. The grid rebuilds the dirty chunks when something asks it a question.

### 2.4 Rounded volumes
By default a shape is its 3D box. A box is right for walls and crates, and wrong for a person, a barrel or a tree.
With `rounded` on (the default), the `volumes` section of the table gives a shape a rounded volume:

| Kind | Volume | Used for |
|---|---|---|
| 0 | box | walls, furniture |
| 1 | figure, a vertical capsule | people and creatures (the default for every actor) |
| 2 | round, an ellipsoid | bushes, rocks |
| 3 | upright, a cylinder with a rounded top | barrels, pillars, dead trees |
| 4 | tree, a trunk capsule under a crown | trees |

The volume is fitted to the object's box and to the silhouette of its art, so heights rise towards the middle of the shape.
`record_rounded` stores a surface normal per pixel for these shapes (facing value 5). Light then turns smoothly round a figure, and its shadow is the volume's, not the box's.
The `normals` debug view shows these normals as false colour.

### 2.5 The colour ramp: 8-bit and full colour
Exult draws in 8 bits through the game's 256-colour palette, and the ramp turns a light level into a colour for each palette index.
The stops of the ramp are the game's own palettes. They are not invented:
1. black;
2. the **ambient** palette for the hour (the night palette the clock chose, scaled by the Ambient slider);
3. the brighter reference palettes, in order of luminance, taken from the game's CANDLE, SINGLE_LIGHT and MANY_LIGHTS palettes, each warmed (below);
4. DAY, the full colour of the pixel.

Two paths show the ramp.
- **8-bit path** (`colour` off, or no renderer). `build_remap` makes a table of 32 levels by 256 indices. Each entry is the palette colour closest to the ramp's colour, found in CIELAB, not RGB, so a near match looks near. The palette shown is changed to suit. Lit water takes the ambient night colour, but no lamp pools.
- **Full-colour path** (`colour` on, the default, needs a renderer). `build_colour_ramp` makes, for each level and index, a multiply and an add texel. The window draws the light as a layer over the frame (128 means "unchanged"). Nothing snaps to the palette, so colour is smooth. The ramp is built again only when the palette or a slider changes. The layer stays inside the game area.

In the full-colour path, a light's own colour from the table shows where a pixel's lights are not the default colour: the share of the level above ambient takes that colour. The 8-bit path uses brightness only.
The cycling water colours (0xe0 to 0xe7) are lit like the rest. See [shaded-light-fog.md](shaded-light-fog.md).

**Amber, not pink.** Lamplight should read as amber: measured as a gain over the pixel's DAY colour, red at least green, and green at least blue.
In Serpent Isle the CANDLE palette takes more green than blue away from grey stone and grass. Mixing it half and half with amber still left green's gain lowest, so lit stone went pink, and pink-magenta in the falloff. DAY's orange brick went redder than DAY.
The fix is in `warm_stop`, `Warm_green_need` and `Warm_ramp_green`. Green's gain is lifted to a bound: at least blue's, at least halfway from blue's to red's, at least 0.8 of red's, and never above red's. The colour is then scaled back to the stop's luminance, so lamps are as bright as before.
A channel that DAY barely has (under 6 of 63) says nothing about the light, so it is skipped. Without that rule, brick went olive.
Every ramp colour between the night and a light stop gets the same bound, eased in over the first third, so night pixels do not change.
The 8-bit snap also scores a colour that is more pink than wanted worse, so warm grey does not snap to dusky pink.
`colour_warmth` 0 leaves the game's palette colours exactly as they are.
The palettes in the game files are never edited.

In a headless sweep of Monitor, Moonshade and Fawn, on both paths, with brightness 50 to 200 and night tint 0 to 100 (72 runs), the count of magenta falloff pixels went from 46 835 to 0 in the worst case (Monitor, brightness 150, radius 160). All 72 runs passed after the fix.

### 2.6 Night tint, ambient and the sun
**Ambient.** The clock still picks the palette for the hour. With shaded light on, it picks the one without lamps. The ambient level `A` is that palette's luminance relative to DAY, times the Ambient slider.
Pixels with no light on them sit at `A`.
Ambient above about 140 does little. At about 150 and over, the night level passes CANDLE's luminance, the warm stop drops out, and pools go from teal night straight to DAY with no warmth.
Brightness (not Ambient) is the way to a lighter night.

**Night tint** (`night_tint`, 0 to 100). It recolours the ambient stop only, keeping each colour's luminance. 0 is the game's own night colours, 50 is neutral grey and 100 is cool blue.
Its weight is full in the dark and fades to nothing by dusk and dawn. Lamp and fire light stay warm.
**Night cap** (`night_cap`) holds the night palette's brightest colours, such as the blue water ramp and pale stone, to the ambient level of their DAY brightness.

**The sun.** With `sun/enabled` on, the day is lit by a sun that moves with the game clock. It is worked out once per game minute, not per frame.
- It rises at 06:00 in the east, passes through the north at 13:00 and sets at 20:00 in the west. It does not pass overhead. With the view looking down from the south, a sun in the north throws noon shadows towards the viewer, onto ground you can see.
- Elevation is 0.17 + 0.71 sin(a) radians, so about 10 degrees at dawn and 51 at noon. Shadows stay long.
- Its strength fades in over the first part of the morning and out before dusk. Overcast takes `overcast_soften` of it, and fog takes most of it.
- A surface in the sun's shadow loses `sun/shade` (22 per cent) of the day's light. A wall facing away from the sun takes `sun/face` of that.
- A room with a roof gets `sun/indoor` less light. Daylight spreads into a room through doors, windows and gaps for `sun/reach` tiles (default 5), and a window's sunbeam is found with a grid ray.
- Lamps in the open give no light in full day (`lamp` in `Shaded_sun_result`). Lamps indoors, with the roof hidden, and carried lights stay on.

### 2.7 Weather
The weather comes from Exult's own effects (clouds, overcast, fog, lightning, rain, snow). The lighting follows them. It adds no weather of its own.
- **Overcast** uses the game's overcast palette as the ambient. It weakens and softens shadows by `overcast_soften`.
- **Clouds.** Each cloud sprite makes a mask. A pixel open to the sky (the sky map from the grid says so) loses `cloud_shadows` (40 per cent) of its sky light under a cloud. Edges blur over `cloud_softness` tiles. The shadows follow the clouds in steps (section 6).
- **Fog.** Density depends on height (`fog_height`, `fog_depth`), distance (`fog_distance`, `fog_fade`) and a slow drifting patchy pattern (`fog_variation`, `fog_drift`). The Avatar keeps a share of clear air round them (`fog_near`). Lamps light the fog round them and make it thicker there, a halo (`fog_halo`). Fog is drawn over the pixel in the fog colour, lit by the sky and the lamps. Keys are in [shaded-light-fog.md](shaded-light-fog.md).
- **Lightning.** A flash is a sky light from a fixed direction with its own traced shadows, so it lifts faces turned to it as far as shadows let it through. It is not the old LIGHTNING tint.
- **Rain and snow.** Drops and flakes are marked as the effect draws them. In the open each takes the sky and lamp light where it is, without facing or shadows, and the flash.

### 2.7a Cloud cover map (`weather/cloud_map`)
The cover under a cloud is worked out per pixel and per cloud in the light pass. With `cloud_map` set to `coarse` the cover is worked out once on a grid of world pixels (spacing `cloud_cell`, default 4) and the light pass reads it with bilinear interpolation. The clouds' masks are already blurred over `cloud_softness` pixels, so the cover changes slowly and a 4-pixel grid stays within 0.16 of the per-pixel cover at worst (mean 0.0001), which is at most one light level.
- `Shaded_cpu::build_cloud_map` (`shadedweather.cc`) is a pure function of the weather set and a rectangle, with no SDL and no game state, so it can be split over cores or moved to a GPU pass. `Shaded_cloud_map::sample` returns -1 outside the rectangle and the light pass then uses the per-pixel cover.
- The map covers the game area plus 128 world pixels on each side. It is rebuilt only when the cloud hash, the blur or the cell changes, or when the view comes within 64 pixels of its edge. With no cloud shown it is not built.
- Cell 1 gives exactly the per-pixel cover. Off (the default) is the per-pixel path, unchanged.
- The world wraps: a position a world away reads the same cover, and a map may span the world's edge.
- Debug: `EXULT_SHADED_CLOUD_CELL` overrides the config (0 is off). With `EXULT_SHADED_VERIFY` each checked paint is also lit without the map; `SHADED-TIMING` ends with `cloud_cmp_px` (levels that differ), `cloud_cmp_max_level` and the cover error. `EXULT_SHADED_CLOUD_COMPARE_DUMP=dir` writes grey images of the levels without the map, with it, and their difference.
- Self-test: `EXULT_SHADED_WEATHER_TEST=1` runs six map checks (cell 1 identical at 1000 points, wrap, cell 4 error, outside, world edge, no clouds).
### 2.8 Light spells as a radius
Without shaded light, Light and Great Light turn the whole screen to a daylight palette, and the Helm of Light runs the game's infravision call.
With it on, the spells do not change the palette. The clock keeps its ambient and night stays night.
The Avatar carries a light instead, at hand height, so shadows block it and it moves with the Avatar like a torch.
The spell's length is the same as without shaded light. The table's `magic` section sets the lights:

| Spell | Radius, tiles | Brightness, % | Colour |
|---|---|---|---|
| Light | 6 | 140 | 217 / 235 / 255 |
| Great Light | 12 | 180 | 217 / 235 / 255 |

Great Light wins over Light, and there is one light only. The game keeps a spell tier for this (`get_special_light_tier`).
The Helm of Light is not a spell. It is a light source, and it lights as a carried light by its row in the lights section (radius 8).

### 2.9 Partial repaints and kept shadow maps
Exult repaints only the parts of the screen that changed, and the light pass has to give the same pixels a full paint would.
Three things keep that true without lighting the whole game area each tick.
- **Widening.** A partial paint is grown only on the far side of each light that reaches it. A changed object can shade only what lies behind it as seen from the light (`Far_side`), plus a margin for the blur and the sampling.
- **Kept levels.** The record is hashed in blocks of 16 px. If nothing the levels depend on changed (lights, sliders, weather, grid generation), `plan_relight` lights again only the blocks whose record changed, and those that read a map cell that differs from that light's earlier map. The rest of the old levels stay.
- **Kept maps.** The shadow maps of lights on screen are cached. The last four maps of a light are kept, since a flame cycles through a few frames. Maps of other lights go after 8 paints. When a map is built again from an older one (`retrace_changes`), only the cells a changed block can reach are traced again.

Anything the whole frame depends on, such as a new light, a slider, a cloud step, a fog step or an opened door, paints the whole game area again.
`EXULT_SHADED_VERIFY` checks all of this (section 7).

## 3. Design choices
**The game's own palettes.** The ramp is built from DAY, CANDLE, SINGLE_LIGHT, MANY_LIGHTS and the clock's night palettes. Nothing re-colours the art. A mod that changes the palettes changes the lighting with it. The 8-bit path stays close to the original look and still works without a renderer.
**Data per game.** Each game has its own table, `data/bg/shaded_light.txt` and `data/si/shaded_light.txt`, bundled in the game's flx file. No shape number is in C++. A shape that is a light in one game is a wall in the other (782 is flaming oil in Black Gate and a wall in Serpent Isle).
**Mods override rows.** A mod's `<PATCH>/shaded_light.txt` only needs the rows it changes. The same shape and frame replace the row in the game's table. A mod can also make a statue a figure, or a new object a light, in its own rows. The grid's overrides work the same way, in `<PATCH>/shaded_grid.txt`.
**Table tunes, game decides.** A row only changes an object that is already a light. A shape with no row uses the formula. Mods add a light source with `light_data`, as before, then tune it in the table.
**No per-frame polling.** Work runs on events or at a low fixed rate: the sun once per game minute, fog drift in quarter-tile steps, cloud shadows every 500 ms, grid rebuilds on dirty chunks, ramps when a palette or slider changes. A frame with nothing dirty costs microseconds.
**Self-contained passes.** Each stage is a function over plain arrays, with explicit inputs and outputs, in the `Shaded_cpu` namespace, apart from game state and SDL. The tunables are in one struct (`Shaded_light_params`) laid out for a shader uniform block (std140). Weather records are fixed-size too. A pass can be split across cores now (the light pass runs in bands on a worker pool). It could move to a GPU compute pass later, and the single-thread run stays a working fallback.
**Off means off.** The option off gives the stock palette path. The renderer adds no per-frame work and the occlusion grid allocates nothing.

## 4. The data format
The tables are plain text, one row per line:
```
:shape/frame/radius/brightness/red/green/blue/height/flags
```
A blank field keeps the formula's value, and fields left off the end of the row do too. `-1` for the frame means every frame not listed.
The comment header at the top of each table file is the full description, including the flags (area light, off, glow, hidden, soft falloff). Read it there:
- [data/si/shaded_light.txt](../data/si/shaded_light.txt) (Serpent Isle)
- [data/bg/shaded_light.txt](../data/bg/shaded_light.txt) (Black Gate)

The files have these sections, each with its own header:

| Section | What it holds |
|---|---|
| `version` | The table version (1). |
| `lights` | Rows for objects that are light sources in the game. |
| `magic` | The Light and Great Light spells, by kind (0 or 1). |
| `volumes` | Rounded volume kind per shape and frame (section 2.4). |
| `glows` | Things that glow and are not light sources. |

Without a table, or if it cannot be read, Exult prints `SHADED: no light table` and uses the formula.
`EXULT_SHADED_TABLE_AUDIT` prints each row as the game resolves it, next to the formula for that shape's `light_data` brightness.
The shapes' `light_data` rows stay in `shape_info.txt`, as for the game's own lighting.

## 5. Settings and config keys
All keys are under `config/video/shaded_light/`. Percentages are whole numbers. The Options rows are in the lists above.
The one-line help for each key is in `data/mui_config_keys.txt` on the wiring branch, which also adds the Options rows.

| Key | Default | What it does |
|---|---|---|
| `enabled` | no | The on switch. Read at start-up. |
| `threads` | 0 | Worker threads for the light pass. 0 picks one per core, up to 8. |
| `brightness` | 100 | Brightness of every light. |
| `radius` | 100 | Reach of every light. |
| `ambient` | 100 | Night level away from lights, against the night palette's own. |
| `softness` | 100 | Softness of the falloff. Higher needs more light to reach full brightness. |
| `facing` | 50 | Light a wall gets that faces away from a light. |
| `dither` | yes | Dithers the 32 levels to hide banding. |
| `shadows` | yes | Walls, roofs, people and furniture cast shadows. |
| `shadow_strength` | 100 | Darkness of a full shadow. |
| `shadow_softness` | 100 | Softness of shadow edges, per cent of half a tile. 0 gives hard edges. |
| `shadow_lights` | 4 | Lights per screen block that get the full trace. |
| `shadow_cheap` | 8 | More lights per block that get the cheap walk. 0 turns the tier off. |
| `shadow_resolution` | 2 | Block size in pixels of the screen trace: 1, 2 or 4. |
| `rounded` | yes | Rounded volumes for people, trees and round shapes. |
| `roof_seams` | yes | Merge roof seam pixels into the slab. |
| `roof_cover` | yes | A light under a drawn roof does not light that roof. |
| `night_tint` | 0 | Recolours the night. 0 game, 50 grey, 100 cool blue. |
| `night_cap` | 100 | Holds pale night colours to their DAY brightness. |
| `colour` | yes | Full-colour overlay. No uses the palette (8-bit) path. |
| `colour_warmth` | 50 | How amber lamp colour is. 0 is the game's palette colours. |
| `colour_pool` | 55 | Where the candle colours sit between ambient and full light. |
| `sun/enabled` | yes | The sun, shade, rooms and beams. |
| `sun/shade` | 22 | Light a full sun shadow takes from the day's. |
| `sun/indoor` | 18 | Light a room with no daylight loses. |
| `sun/face` | 50 | Share of the shade a wall turned from the sun takes. |
| `sun/beams` | 100 | Strength of sun through doors, windows and gaps. |
| `sun/softness` | 100 | Softness of sun shadow edges. |
| `sun/reach` | 5 | Tiles daylight spreads into a room. |
| `weather/enabled` | yes | Weather lighting. |
| `weather/cloud_shadows` | 40 | Share of sky light a full cloud takes. |
| `weather/cloud_softness` | 6 | Softness of cloud edges, in tiles. |
| `weather/cloud_map`, `weather/cloud_cell` | off, 4 | `coarse` samples a cloud cover map instead of working out the cover of every pixel. Cell is the grid spacing in world pixels, 1 to 32. See 2.7a. |
| `weather/overcast_soften` | 50 | How much overcast weakens and softens shadows. |
| `weather/fog`, `fog_scatter` | 100 | Fog density, and how much fog scatters light. |
| `weather/fog_height`, `fog_distance`, `fog_fade` | 4, 6, 3 | Fog layer height, hiding distance, and edge fade, in tiles. |
| `weather/fog_variation`, `fog_depth`, `fog_halo`, `fog_near`, `fog_drift` | 25, 35, 60, 30, 100 | See [shaded-light-fog.md](shaded-light-fog.md). |
| `weather/lightning_shadows` | yes | Flashes cast shadows. |
| `weather/precipitation` | yes | Lamps light rain and snow. |
| `config/video/shaded_light_grid` | no | Build the occlusion grid even with shadows off, for debug dumps. |

Brightness, radius and ambient go up to 200 in the Options screen. The config accepts up to 1000.
The ranges are in `data/mui_config_keys.txt` of the wiring branch.
A cheat key action, `shaded_light_view` (Ctrl+Alt+L in the default key files of the wiring branch), cycles the debug views: height, facing, object, light, unlit, shadow, normals and weather.

## 6. Timings against the render budget
The render budget is rule 9's budget for render features. A frame is one main-loop pass that presented a frame, measured headless on four scenes, with animation at 20 fps (the game's default is 5, which hides most of the cost). The tick is 50 ms.
- **night-still**: Fawn at night, 75 lights, nothing moving but animations and clouds.
- **night-walk**: the same, walking for a minute.
- **day-street**: a busy town by day.
- **fight**: a large fight.

Settings were shaded light on, shadows on, brightness 150, radius 160, ambient 100, softness 90, night tint 0.

| Metric | 960x600 and 1146x480 | 1720x720 |
|---|---|---|
| p50, default threads | 8 ms or less | 16 ms or less |
| p95, default threads | 25 ms or less | 40 ms or less |
| p95, 1 thread | 50 ms or less | report only |
| Idle CPU, still lit scene, no weather effect | stock + 5 points of one core | same |
| Idle CPU with a cloud, fog or rain effect | stock + 20 points | same |
| Open window or menu | no world repaint while nothing changes | same |
| Feature off, or data absent | identical to stock | same |

Measured, p50 / p95 in ms, shown frames over 20 s, one run per cell (about 20 per cent noise):

| Size | Scene | Off | On, default threads | On, 1 thread | Machine load |
|---|---|---|---|---|---|
| 960x600 | night-still | 2.0 / 23.2 | 5.5 / 20.6 | 5.5 / 26.5 | 4-5 |
| | night-walk | 2.2 / 23.3 | 9.5 / 20.2 | 8.2 / 31.7 | 3 |
| | day-street | 2.3 / 6.6 | 8.9 / 18.8 | 15.2 / 37.4 | 2-3 |
| | fight | 2.8 / 6.8 | 6.3 / 17.0 | 19.8 / 44.8 | 3-4 |
| 1146x480 | night-still | 3.0 / 23.1 | 6.4 / 19.6 | 5.5 / 29.4 | 3-4 |
| | night-walk | 3.1 / 23.3 | 6.3 / 20.9 | 5.5 / 32.2 | 3-5 |
| | day-street | 3.3 / 6.6 | 6.9 / 17.1 | 20.6 / 39.1 | 4-6 |
| | fight | 3.6 / 6.7 | 6.2 / 17.9 | 13.2 / 35.2 | 3 |
| 1720x720 | night-still | 6.0 / 23.2 | 10.7 / 25.6 | 10.9 / 55.2 | 3-4 |
| | night-walk | 6.0 / 23.3 | 10.7 / 26.9 | 12.9 / 56.3 | 16-27 |
| | day-street | 9.8 / 16.2 | 43.8 / 65.5 | 91.8 / 117.5 | 15-23 |
| | fight | 9.9 / 15.9 | 39.7 / 59.4 | 93.1 / 98.6 | 21-42 |

The p95 of 23 ms in the "off" night rows is stock Exult: full repaints of the animated night scene. The budget compares the lit run against a fixed ceiling, not against that column.

How it stands:
- **960x600 and 1146x480 meet the budget** in all four scenes at default threads (p50 5.5 to 9.5 ms against 8; the 9.5 is night-walk at 960x600, inside the noise) and at 1 thread (p95 26 to 45 ms against 50).
- **1720x720 night scenes meet it** (p50 10.7 ms against 16, p95 26 to 27 ms against 40).
- **1720x720 day-street and fight do not** (section 7).
- **Idle CPU**, scale 1, night-still: 9.7 per cent of a core with clouds off, against 5.7 to 5.9 unlit (+4 points, inside +5). With a Clouds effect running it is 23.6 to 26.0 per cent, which is +18 to +20 points over stock and at the limit of +20. At scale 2 with the 2xBR scaler, it is 58 to 67 per cent against 42 to 46 unlit. Most of that gap is the scaler, which is stock.
- **Open window:** a journal window held open for 9 seconds gave 10 repaints in 755 loop passes, with an idle pass of 14 to 16 microseconds and no world repaint while nothing changed.
- **Where a lit frame goes.** At 1720x720 day-street, a lit frame is four to five times the unlit one (10 ms). Most of that is the map paint with recording (9.7 ms against 2.0), the light pass (16 ms, mostly cloud cover) and the colour overlay at show (11.6 ms against 7.6).

These numbers were measured on the Edition build before the clean-up. The clean branch holds the same lighting code after formatting, and the timings were not run again on it.
They are from one Mac, under the load noted in the table. The loaded 1720x720 rows are inflated, but two separate runs agree (day-street p50 44.8 and 47.2 ms).
Not measured: real audio, a real window and the GPU path.

## 7. Known problems and limits
- **Clouds cost most of a day scene.** In day-street at 960x600, 1 thread, the lit scene with clouds off is 5.8 ms p50, and with clouds 34 ms. Cloud cover is worked out per pixel and per cloud. The cloud step (500 ms) and a wrap without `fmod` cut it (light pass from 38.0 to 20.2 ms per paint), but clouds are still about 80 per cent of the day cost.
- **The cloud pass.** The cached cloud-cover map is built (section 2.7a, off by default). Lighting only the pixels a cloud covers and an ambient-only relight are not built. Timings and limits: [cloud_pass.md](cloud_pass.md).
- **1720x720 day-street and fight fail the budget.** Lit p50 is 40 to 44 ms against 16, and p95 is 59 to 65 ms against 40. At 1 thread p50 is 92 ms. The runs were at high load, but two runs agree. These cells were the reason for the cloud pass. With the map, and on a quieter machine, they read 24 to 27 ms p50 (waived by James, 6 Dec; see [cloud_pass.md](cloud_pass.md)).
- **Cloud shadows move in steps.** The Clouds effect moves its clouds every 100 ms. Each move that changes the shadows relights the whole game area, so the shadows follow every 500 ms by default (`EXULT_SHADED_CLOUD_STEP`; 250 was the earlier default). Clouds drift 2 to 3 px per 100 ms and the shadows blur over 6 px, so a step is under the blur. At the 500 ms default, idle CPU with a cloud is about 17 to 18 points over stock, and the shadows hop up to 12 px at the fastest cloud speed. The default was changed from 250 to 500 ms because 250 missed the +20 point idle-CPU limit; James checks the motion in game.
- **Full relights.** A change of a light, a slider, a cloud step, a fog step or an open door paints the whole game area again. A busy scene at 20 fps paints about a third of the screen each tick, so lit frames cost several times the unlit ones.
- **Ambient above about 140** gives grey-teal pools with no warmth. The slider range is not narrowed. Brightness is the way to a lighter night.
- **8-bit water.** Cycling water takes the ambient night colour and no lamp pools in the 8-bit path. In the full-colour path it is lit like the rest.
- **Lit pixels the lamp rule leaves.** After the amber fix, the "violet" pixels left in a check are objects whose own DAY colour is lavender or crimson. They are not light tints.
- **No byte-for-byte proof for "off".** The off path is the old code path, and nothing runs with it off, but no frame comparison against stock Exult has been made. The partial-paint check below is the only automatic check on the feature's own output.
- **Not tested here:** Linux and Windows builds (CI), clang-tidy, and a stock comparison. Sanitiser runs (ASan, UBSan, TSan, 25 s on each of the four lit scenes, 8 worker threads) were clean before the clean-up, and were not run on the clean branch.
- **Shadow edges are still box edges.** Furniture without a volumes row is shadowed as its 3D box, so a chair's shadow is a box's shadow with a penumbra of `shadow_softness`, not the chair's legs and back. A volumes row (kind 3 upright, 2 round) rounds it. Two lights make two shadows of one table; that is what light does, and turning shadows off (`shadows`) is still the choice for players who prefer the flat look.
- **Wall-mounted light rule.** It reads the grid, so a light standing in a solid cell for another reason (a candle on a 1-tile solid table at its own height) is moved too, by under a tile. None was found in the towns checked. A light in a solid cell with both east and south closed stays where it is.
- **Weather after a load.** The lighting follows whatever the effects are doing. Restoring clouds and fog from a save depends on the separate weather-in-saves fix.

### Debug switches
These are environment variables, not config keys. Exult does not read them from `exult.cfg`.

| Variable | What it does |
|---|---|
| `EXULT_SHADED_VERIFY` | After every lit paint, light the whole game area afresh (one thread, no cache) and count pixels whose level differs. A partial paint that left a stale shadow shows up here. It makes every lit frame 5 to 45 times slower. Exult prints a line at start-up when it is set. A benchmark must not inherit it: a run with `verify_paints` above 0 is rejected. |
| `EXULT_SHADED_CLOUD_STEP` | Milliseconds between moves of the cloud shadows. Default 500 (James, 6 Dec; it was 250). Set the variable to 250 to restore the old step. 0 is every paint. It is an environment variable, not a config key. |
| `EXULT_SHADED_CLOUD_CELL` | Cloud cover map grid spacing in world pixels. 0 is the per-pixel cover. Overrides `weather/cloud_map`. |
| `EXULT_SHADED_CLOUD_SHADOWS` | Cloud shadow strength in percent. 0 has no cloud shadows, which shows the cost of clouds. |
| `EXULT_SHADED_THREADS` | Light pass threads. 1 runs on the main thread. |
| `EXULT_SHADED_FOG_TIME` | Freezes the fog drift at this time in seconds. |
| `EXULT_SHADED_WALL_MOUNT` | 0 leaves wall-mounted lights in the wall's tile (the old behaviour), for comparisons. |
| `EXULT_SHADED_LOW_FURNITURE` | 0 lets the grid shadow low furniture for every light again (the old behaviour), for comparisons. |
| `EXULT_SHADED_WEATHER`, `EXULT_SHADED_NIGHT_TINT` | Weather off (0) or the night tint in percent, for comparisons. |

The tests and dump tools use many more `EXULT_SHADED_*` variables (view, hour, dump, shadow parts and so on).
They are listed in `run_debug_hooks` and `read_config` in `shadedlight.cc`. They are for developers, and a runner that does not set one should clear it.

## 8. What's next
These are possibilities. None is promised, and none is scheduled.
- **The cloud pass.** A cached or coarser cloud-cover map, then a cloud relight that touches only the ambient term. The aim is the render budget at 1720x720 in day-street and fight.
- **A sun sweep.** The sun's shadow could be found by one sweep along each line of the height map (the co-op friend-mode lighting does this), instead of testing each pixel against the grid. It might be cheaper. It has not been tried here.
- **The GPU.** The passes and structs are laid out so a shader could mirror them, and the backend switch has a `gpu` value that falls back to the CPU today. A GPU path would need a GPU device in Exult's renderer first. Upstream PR #1066 is working on that.
- **Data tables to flx.** The grid's table (`shadedgrid_data.h`, 670 lines of source) is compiled in. It could move into the flx file with the other tables.

## 9. Credits
- **The Exult team.** Shaded light is built on Exult's engine, painter, palettes, weather effects and data-file readers. The tables and the grid follow Exult's own `light_data` and shape info rules.
- **Serpent Isle data notes.** Checked with the game's own shape names and a night dump of Fawn: 782 is "wall" in SI (flaming oil in Black Gate) and 998 is "statue", so neither is a light. 926 (the Serpent Sceptre) exists only in the developers' test room and has no light. 992, the burning urn, is bright (strength 7). The street lamp tests used Monitor and Moonshade. See [si-light-data-upstream.md](si-light-data-upstream.md).
- **Black Gate data notes.** The street lamp post (shape 889) gives light. 782 is flaming oil, and keeps its row (it is a wall in Serpent Isle, so SI has no row for it).
- **Layout.** This document follows the layout of the lighting document in the Exult co-op friend-mode branch, which explains the same sort of renderer in the same way.
- **XCAST3D (Quest of the Companions).** The lamp walk rules, the sun direction model with shade fading in after dawn, and checking the overlay against a copy of the unlit world are his ideas (https://github.com/xcast3d/exult-co-op-mode, standalone/lighting; GPL-2.0 or later). Our code is written afresh for the grid and has none of his; the layout of this document follows his lighting document. AUTHORS lists him.
