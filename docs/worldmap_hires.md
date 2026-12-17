# High-detail world map (Modern)
Edition T. Branch `feature/worldmap-hires`, card `.agents/tasks/pm/cards/worldmap-hires.md`. Builds on the world map (`docs/world_map.md`).
## What it does
In the Modern style (and a mod theme), the world map shows the overworld drawn tile by tile from the player's own game
files plus the mod's patch: terrain, buildings, roofs, water and ice. Fog of war, quest markers, pins, the Avatar, zoom
and pan work as before, over the detailed picture. Classic and Enhanced are unchanged, and so is Modern with
`config/video/worldmap/detail` off.
Places of interest are coloured discs with a glyph for each kind (town amber, Serpent Gate violet, way below ground
rust, dock teal, landmark gold, other place slate), with a legend. No letters.
## How it is made
- **Nothing is shipped.** The picture is rendered at run time from `<STATIC>` and `<PATCH>` (flats and fixed objects of
  the loaded map 0, without actors, eggs and loose items) and kept in `<HOME>/worldmap_cache/si-<stamp>.wmc`.
  `EXULT_WORLDMAP_CACHE` overrides the folder, `EXULT_WORLDMAP_THREADS` the thread count (default cores / 4, 1 to 4).
- **In the background.** `World_hires` (`worldmap_hires.*`) starts 4 s after the world map loads, or when the window
  opens. The main thread reads the map in slices of at most 5 ms a frame; then a worker thread draws and writes the
  cache. Until it is ready the plain picture shows, with "Drawing the detailed map: N%". Gathering and drawing take
  about 3 s on the test Mac (4 threads) after the map is read.
- **The passes** (`quests/worldmap_render.*`, no SDL, no game state): `draw_band` (flats, then objects by lift, y, x;
  8 px a tile), `halve` (colour average to the palette), `render_cache` (bands on threads, a pyramid of 6 levels of
  256x256 tiles, 4 px a tile at level 0, deflated), `Cache_file` (random access), `Fog_mask` and `compose_view`
  (tiles plus fog into the view's pixels).
- **Stamp.** Names, sizes and times of `u7map`, `u7chunks`, `shapes.vga`, `palettes.flx`, `initgame.dat`, `tfa.dat`,
  `u7ifix*` and `worldmap_si.txt` in both folders, plus a render version. A change makes a new cache; caches of other
  files are removed after 30 days. The picture shows the map as the first save to need it sees it (fixed objects only),
  so a map change made by the story after that is not redrawn until the files change.
- **Fog.** A pixel of an unrevealed chunk is the mist colour with cloud noise, never a map pixel (checked by
  `expect-map-fog clean`, which composes again over scrambled tiles). The soft edge lives inside revealed chunks.
- **Memory.** At most 384 decoded tiles (24 MB) are kept; the composed view is kept while the camera and fog stay.
## Zoom
Whole steps 1 to 8, each 1.55 times the last (the plain picture adds 1). Zoom 1 shows the whole island, zoom 8 about
6 screen pixels a tile.
## Points of interest (James, 16 Dec)
No type words such as "shrine" or "temple". The statue sites (shapes 305 and 724) are landmarks; the confirmed names
(Grand Shrine of Order and of Chaos, Temple of Discipline and of Emotion) are `name poi` rows in
`worldmap_poi_si.txt`; the others stay "Landmark". The "Obelisk" rule (shape 812, an iron maiden) is gone. A mod's own
`shrine` regions still work.
## Config, ids, tests
`config/video/worldmap/detail` (yes; Options row "Detailed world map"); strings 0x13B0-0x13B3 (registry section 33).
Tests: `quests/worldmap_render_test` (`make check`), `tools/mui/tests/worldmap-hires.mui` (headless, run with
`EXULT_WORLDMAP_CACHE` set to a scratch folder). `worldmap.mui`, `worldmap-art.mui` and `batch10-combined.mui` switch
the detail off: they test the plain picture.
## Timings (Mac, 960x600, headless)
Opening with the cache present: first paint under 40 ms; the composed view is reused while nothing changes.
## Known limits
Black Gate: Black Gate has no geography file, so it keeps the cheat-map picture. Black patches are tiles the game
leaves empty (void fill is not applied). Below-ground maps are not drawn. Per-feature budgets and sanitiser runs are
measured at integration.
