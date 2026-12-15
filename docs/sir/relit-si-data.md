# Relit for Serpent Isle: first-draft data and tools

Edition T. Data and tools only: no C++, no renderer change, no GPU run. Branch `feature/relit-si-data`, cut from `feature/relit-port` at `d6e9471be`. Plan: `.agents/tasks/relit/full-analysis.md` 3.4, 3.16 and 6.6.

## What is here

| File | What it is |
|---|---|
| `data/si/hd_lights.txt` | The `[si]` section of `hd_lights.txt`: 399 rows. 357 are drafted by the generator (each ends `# auto: <source>`), 42 are by hand (each ends `# draft, to tune: <why>`). A row with neither tag has been tuned. |
| `tools/sir/relit-si/gen_si_rows.py` | Writes the auto block. Re-runnable. Keeps the hand block, so a tuning round is never overwritten. `--check` says whether the file is current. `--merged-out PATH` also writes the port's `data/hd_lights.txt` with this `[si]` section in place of its own (a scratch copy for a preview; the port's file is not edited). |
| `tools/sir/relit-si/check_si_rows.py` | Coverage table per town; `--detail` lists the shapes still open. |
| `tools/sir/relit-si/si_data.py` | Readers for STATIC (flex, TFA.DAT, TEXT.FLX names, U7MAP/U7CHUNKS, U7IFIX, INITGAME.DAT movables, mod patch folder over STATIC), shaded_light.txt, light_data, environment.txt, and a parser of `hd_lights.txt` that cuts comments the way the loader does (`#rrggbb` is not a comment). |
| `tools/sir/relit-si/hand_rows.txt` | Seed of the hand block. Used only when `data/si/hd_lights.txt` has none. |
| `tools/sir/relit-si/tests/` | 29 pytest tests. No game files needed. |

Run (the game folders are only read):

```
S="<...>/Ultima VII - Serpent Isle/STATIC"; P=mod/serpent_restored/data
python3 tools/sir/relit-si/gen_si_rows.py   --static "$S" --patch $P [--merged-out /tmp/hd_lights.txt]
python3 tools/sir/relit-si/check_si_rows.py --static "$S" --patch $P --detail
python3 -m pytest tools/sir/relit-si/tests
```

If phase 1 changes the row format, change the `*_row` functions in `gen_si_rows.py` (one place per row type) and re-run. `test_data_file_rows_are_in_the_loaders_format` holds the row grammar the loader accepts and fails if a row drifts.

## Where the auto rows come from

- **Surface kinds** (`material`): environment.txt classes first (stone, mud, wood, water, grass, roof, leaves, sand, ice, metal map to Relit kinds; snow, glass and person give no row), then TFA flags (the water flag on ground gives `water`), then item names from TEXT.FLX (grass, sand, dirt, cavern, tile and stone floor, building floors, trees of 5 lifts or more, void). Serpent Isle shares many ground and tile numbers with Black Gate and the names agree with Britannia Relit's rows (the 16 surf shapes, the polished floors, the mountains and the cave rock).
- **Lists by name**: `surf`, `paved`, `fountain`, `smoke` (chimney), `glass`, `gold`, `dusty`, `bare` and `joined` (mountains, snow mountains, ice walls, drifts, pennants), `dusted`, `laden` (evergreen), `ships`, `street_lights`, `rock_flats`, `star_flat`.
- **Lights**: 44 `lights` rows of `data/si/shaded_light.txt` plus every shape `shape_info.txt` gives a `light_data` brightness. Brightness is kept as the game's own scale (candle 1, torch 5, lamp 7) with `-`; a row that sets a percentage is converted with shaded light's formula (percent = 50 + 10 b), and a row with the off flag becomes 0. Colour is the row's colour, else by name (Britannia Relit's colours for torch, sconce, candle, lamp, fire, stove); flicker and height are by name, or the row's height over the shape's lifts. 50 `light` rows result (46 auto, 4 hand).
- **Magic**: the 12 `glows` rows become `magic` aura rows (the moongate becomes `portal`, the energy field `energy`); shapes named "magic helm/shield/armor/leggings/gauntlets/sword/axe/bow" get a pale aura. 39 `magic` rows (21 auto, 18 hand).
- **Known cases**: lamp 526 sways and is a street light; lamp disc 440 gives no light and is not painted.
- **Windows**: the `window` rows of environment.txt, kept only when the shape's name is a window, glass or wall (508 and 512 there are a hammer and a worm in SI, so they are dropped).

## Hand rows (all "draft, to tune")

- **Windows and daylight**: windows 438 and 732 (Moonshade, Monitor), shutters 290 and 291 (`daylight` and `shut`: open and closed frames are not told apart), glass walls 833 and 841, the glass roof 954. Fawn takes its light through wall 158's window frames (auto row). The Ice Plains have none.
- **Magic**: serpent gate 160 (portal), Web of Fate, Moon's Eye, the blackrock serpent and serpent regalia, barrier, the four Walls of Lights, death vortex, serpent rune, the Black Sword, magical wave.
- **Lights the game flags with no table row**: fireplace 442, burner 307, lava 177 and 184.
- **Smoke, hearth, fire**: hearths 442 831 664 712 872; open fires 289 739 796 825 (chimney smoke 982 and fountains 153 326 412 are auto).
- **Water**: surf and water pieces are auto. **No `river` rows**: a row is a centreline in tile coordinates, ordered downstream, and Serpent Isle's rivers have not been traced. Without one the water keeps its own waves.
- **Snow**: snow ground 31 and 32 as `sand` (takes footprints), Serpent Highway `paved`, ice slab 234 `bare`, the Ice Plains' 2x2 five-lift tree 238 and the cypress 327 `laden`, dead trees, fallen trunks and small bushes `dusted`.
- **Other**: grapevine `rounded`, standing stone `stone`, ice ground 9 `polished`.

## Coverage

Towns are the `region` boxes of `quest_places.txt` (the file `sir-ask` is built from; Monitor, Fawn, Moonshade, Sleeping Bull) and a box of ours for the Ice Plains (x 800-1400, y 380-1000, round the Gwani village, Hazard's lair and the ice tongue). Shapes are the ground, fixed objects and the movable objects of a new game (STATIC plus SIR's patch folder). "Row" is any row of the section, a name word included. "Terrain" is TFA class 0 and 14 (ground, walls, roofs, trees, rocks). "Default" is terrain whose plain solid is right and that Britannia Relit leaves unlisted too (walls, floors, carpets, pillars, stairs). "Open" is terrain with neither.

| Town | Shapes | With a row | Terrain | With a row | Default | Open | Lights | No light row |
|---|---|---|---|---|---|---|---|---|
| Monitor | 354 | 143 (40%) | 181 | 119 | 62 | 0 | 6 | 0 |
| Fawn | 351 | 149 (42%) | 189 | 128 | 61 | 0 | 7 | 0 |
| Moonshade | 442 | 202 (46%) | 245 | 167 | 78 | 0 | 11 | 0 |
| Sleeping Bull | 189 | 75 (40%) | 96 | 65 | 31 | 0 | 5 | 0 |
| Ice Plains | 246 | 103 (42%) | 133 | 75 | 58 | 0 | 10 | 0 |

Items (weapons, food, furniture) have no rows and need none: they are solid by default. Three auto rows keep the default look (colour, flicker, height): lights 198 and 649 and the Helm of Light 1013 (its flicker and height). "Open 0" says every terrain shape has been looked at, not that it looks right: the "default" column is a judgement by name.

## Needs eyes

1. **Cave rock named "wall".** Shapes 393, 939, 940, 943, 953, 972 and 980 are `cave` in Britannia Relit's rows (frames of dressed earth stay solid). Serpent Isle names them "wall", so they are left default (Ice Plains has about 1,100 tiles of them). The cavern shapes 279 389 390 391 531 905 924 925 928 are `cave`.
2. **Lamp posts.** Shape 889 stands 53 times in Monitor, 60 in Fawn and 15 in Moonshade, and our SI `shape_info.txt` and `shaded_light.txt` give it no light. Lit lamp 526 appears in none of the five places in a new game. Does the game swap one for the other at night? If not, 889 needs a light row.
3. **Snow ground** (31, 32) as `sand` is a guess for footprints. Ice ground (9, 11, 16, 25, 33, 43-46, 234) as `polished` is a guess.
4. **Windows**: frames of 438 and 732, and which frames of shutters are open.
5. **Serpent gate** as `portal` (it is a solid arch, not a walk-through gate), and the colours of the blackrock and serpent items.
6. **Fireplace and stove hearth smoke** only shows while a roof is over them: check Fawn and Moonshade.
7. **Lava** brightness and colour; **Moon's Eye** and **Web of Fate** rows.
8. **Ships**: the list is names (mast, prow, deck, sails, ship, ship's hold, ship rails, barge). The sea art and SI's own ships have not been seen.

## Not drafted, and what blocks a first SI preview

- **Water colour test.** The shader recognises water by Black Gate palette colours (`frame.glsl:622`, design note 1.5). Serpent Isle's palette differs, so SI water needs the per-game palette-index sets the note asks phase 1 to move to data. Without it SI water is shaded as land or as BG blue, whatever the rows say.
- **Per-game numbers** of `relit_data.h` that this file leaves at Britannia Relit's values: `calendar`, `moons` (Serpent Isle has no Trammel or Felucca), `sky`, `palettes` and `shore`. The calendar depends on open decision 5 (our `seasons.txt`: 120-day year, 30-day seasons, frost line) and the palette ids need a look at SI's PALETTES.FLX.
- **Rivers** (above), **effect sprites** (`sprite`, `spell` rows: sprites.vga of SI not read), **creatures** (`swarm`, `dragon`, `drake` and the ambient wildlife numbers of full-analysis 3.16 item 5), the **climate** (6.6 item 6).
- **Look pages** per town for James (6.6 item 7) need the running renderer and are not part of this branch.
- The generator and checker were run on the author's copy of the game; the tests do not need it.

## Credit

The `hd_lights.txt` format, the row names, the materials and the conventions the auto rows follow (colours of torch, sconce, candle and fire; the lamp 526 and disc 440 treatment; the `bare`, `joined`, `laden`, `paved` and surf lists) come from Britannia Relit's `data/hd_lights.txt`, GPL-2.0-or-later, Copyright (C) 2026 Britannia Relit, as ported in `feature/relit-port` (source commit `f2fdb21`, see that branch's notes). The rows here are our own, for Serpent Isle's shapes; the name-word rows and the values of the fireplace and burner rows are copied. AUTHORS carries the credit in the port branch's wiring commit; this branch does not edit AUTHORS.
