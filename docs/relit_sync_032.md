# Relit sync to Britannia Relit 0.3.2
Edition T (shared technology, Relit tier). Branch `feature/relit-sync-032`, cut from `sir-integration` ba1879cfe. Card: `.agents/tasks/pm/cards/relit-sync-032.md` (the workflow's own folder, not in the repo). Not announced.
The sync brings our Relit port from Britannia Relit 0.2.2 (master c9e6bef) to **v0.3.2** (735b384, 26 Dec 2026). This doc covers what the renderer, shader and data step took (this section), and the two shared-engine fixes. The relief step ("light follows the shape of things") and the checks have their own sections at the end, filled in as those steps land.
The Relit renderer itself is in `docs/relit_port.md` (its "Sync to 0.3.2" section is this story in brief). Weather is in `docs/relit_weather.md`.
## Credit and licence (engineering policy rule 16)
| | |
|---|---|
| Original author | Britannia Relit `<britannia.relit@gmail.com>` |
| Reporter and fix author for the issues below | vandrioni (`205427991+vandrioni@users.noreply.github.com`) |
| Source repo | https://github.com/britannia-relit/britannia-relit |
| Tag and commits | v0.3.2, 735b384 (26 Dec 2026); the changes since c9e6bef are in f664085 (v0.3.0), 41f667e (v0.3.1) and 735b384 (v0.3.2) |
| Licence | GPL-2.0-or-later |
| Ours | commits by lucky-git-repo with `Co-authored-by: Britannia Relit <britannia.relit@gmail.com>` (and `Co-authored-by: vandrioni <...>` on the commits for the issues he reported or fixed) and a body line naming repo, tag, commit and licence. `AUTHORS` says "synced to 0.3.2 (735b384)" and carries vandrioni's entry. |
| Asked for by | ectorhga (#13, the CRT over the interface) and morganrpg (#7, weather that changes gradually). Named here, no trailer. |
Every licence header is unchanged. Our changes are marked `changed from v0.3.2:` in the code. The CC BY-NC sound files are not copied.
## What upstream changed, and what we did with each item
| # | Item | What we did | Where |
|---|---|---|---|
| #9 | Hang when an explosion's damage starts a conversation | Fixed on in every mode (a stock bug): the conversation no longer waits on the sprite whose handler is running. Our exult PR #1097 is a different bug (a lost `frame`) and stays. | `usecode/conversation.cc`, `effects.cc/h`; `tests/nested-usecode-conversation.sh` |
| #10 | SI shutters: opening darkens the room | New row command `shut_frames`; rows `daylight_frames 290/291 0-7`, `shut_frames 290/291 0-3`. | `data/hd_lights.txt` [si], `hdlights.cc` |
| #11 | Crash in `collect_lights` for a party member off the map | Nothing to do: `relit_collect.cc` already skips a party member with an invalid position. | |
| #12 | Red damage flash stays through a conversation | Not applicable: their bug comes from a non-blocking `flash_red`; ours is stock. | |
| #5 | Toggle for the new smooth movement | Not ported (creature motion and party formation are not ours). | |
| #7 | Weather changes too abruptly | Eased rain, snow and fog; slower recession of puddles and settled snow. | `relit_frame.cc` |
| #13 | CRT covers menus and conversations; flat glass | `crt.frag`/`post.frag`, `hd_crt_ui` (yes), `hd_crt_flat` (no), the interface painted before the tube's pass, the pointer mapped through the barrel. | `lightrender.cc`, `imagewin.cc/h` |
| #14 | Cave mist leaves hard rectangles where floors meet | New `air.frag`; `patch 194 840 843 844`. | shaders, `data/hd_lights.txt` |
| #15 | Cave drip pools show as flat grey discs | New `cave_pool_level`, `pool_floor`, `cave_water` in `frame.glsl`; mist trails behind the party. | shaders, `relit_collect.cc` |
| #16, #19 | Rain on upper floors, wall tops and cave rooms beside a house | Upstream's rule, as pure functions with tests. **Our `ec12ee257` (`fix/relit-rain-upper-floors`) is dropped**, not merged or cherry-picked: v0.3.2's rule is a superset (caves beside a house, the upstairs roof, the cache key). | `relit_frame.cc`, `relit_collect_core.cc` |
| #17 | Laws and Battle (fleeing pirates and cyclopes) | Not ported (tactical combat is not ours). | |
| #18 | Rain among the stars in a crystal ball | `void_view`, and `material 63:16-19,28-31 void` rows. | `relit_frame.cc`, `lightrender.cc`, `data/hd_lights.txt` |
| #20 | Blue rectangle on snow | `snowcap` rows now also give the shape a stone base. | `hdlights.cc` |
| #21 | The Guardian's face turns the scene light grey | Index 246 tinted only while face 296 is shown, with Relit on. | `usecode/conversation.cc` |
| dragon | Breath as a jet of flame | Jet rendering; the fireball sprite is skipped only with Relit on. | `relit_collect.cc`, `effects.cc` |
| (relief) | "Light follows the shape of things" (v0.3.0) | Depth and normals from the art of furniture, props, weapons, ships, trees, signs, boarded and paved floors and roofs, behind Relit. Every shape-keyed table is `relief` rows. See "Relief" below. | `imagewin/relit/relief/*`, `rooflighting.*`, `ibuf8.cc`, `vgafile.cc`, `relit_stamp.cc`, `data/hd_lights.txt` |
Not ported, by decision: World Builder, sound (CC BY-NC assets), tactical combat, creature motion and cyclops walk, party formation, wildlife and terrain-raise changes, the RGB-D feed and the packaging, setup screen and branding changes.
## How each ported piece works
### Shaders and the uniform blocks
`imagewin/relit/shaders/` gets v0.3.2's `air`, `crt`, `lighting`, `post` and `water` shaders with their SPIR-V headers (verbatim; the 0.2.2 copies were identical to upstream's), `frame.glsl`, and the new `powder.glsl` and `verge.glsl`. The scene uniform block gains `mist_info`, `mist_trails[9]` and `dragon_jets[8]` at its tail, read only by the air pass. A wrong offset renders black on the GPU and cannot be seen on a Mac, so `lightrender.cc` has `static_assert`s on those three offsets and on the block's size against frame.glsl's all-`vec4` std140 layout (the block is 4064 bytes of the 4096 SDL allows). The post pass binds four more textures (11). The air pass's blur inputs use the linear sampler.
`Light_renderer::draw(dst, encoded_depth, paint_ui)` takes the RGB-D output flag and a callback. We pass no output flag (there is no RGB-D feed here, so it is always reported false) and `effects_tex` stays `R8`.
### Weather easing (#7)
`fx_rain`, `fx_snow` and fog move towards the egg's value with `1 - exp(-dt / 2)` and snap to zero below 0.002. Wetness and settled snow come on at `1 - exp(-dt / 1.5)` and go at `1 - exp(-dt / 12)`. One clock (`cloud_dt`) drives all of it.
### Roof rule (#16, #19)
With the Avatar inside, a roof found below the render skip lift is a shown upper floor or a wall's body, so the roof is what is hidden above it. `Relit_roof_above_shown(roof, skip_lift, hidden, next_roof)` keeps `roof` when it is already at or above the skip lift, else takes `hidden` (the lowest blocked lift at or above the skip lift), else the next roof above, else keeps it. The Avatar's own floor upstairs takes the same rule. A cave tile seen from an adjoining house takes the hidden roof (`Relit_dungeon_roof`); outdoors exposed rock still gets rain. The roof map is rebuilt, not just scrolled, when the first hidden lift or the in-cave state changes (`Relit_roof_map_stale`, `Light_frame::roof_skip`). All three are pure functions in `relit_collect_core.cc`, tested in `relit_collect_test` (ec12ee257's six checks, the cave rule and the cache key).
### Crystal ball (#18)
`Light_frame::void_view` is true when more than half of the ground sampled in view (every second tile) has the void material by the `hd_lights.txt` rows. `lightrender.cc` then zeroes rain, snow, fog, clouds, gale, ice, lightning and the moons, and the shaders show the stars. The survey described a 40 to 80 percent fade; v0.3.2's code is the plain "more than half" test, which is what is ported.
### Shutters, patches and snow caps (#10, #14, #20)
Data only, apart from the loader. `shut_frames <shape> <frames>` marks the closed frames (30 percent of daylight through); `daylight_frames` lists the frames that let daylight in. The frame lists are parsed and looked up by `Hd_rows::parse_frames` and `Hd_rows::frame_listed` (header-only, tested). Our overlay row `daylight 290 291 954` became `daylight 954`, so the overlay cannot re-mark the open frames.
### CRT over the interface (#13)
With a CRT look on and `hd_crt_ui` yes, `Image_window::draw_lit` gives the renderer a callback that covers the borders and composites the interface layers onto the tube's source texture (alpha marks the interface's coverage, which `crt.frag` samples at its own resolution). `UpdateRect` then skips its own `composite_layers`. The pointer is mapped through the barrel in `screen_to_game` (`crt_input_curve`). `hd_crt_flat` zeroes the curvature and the rounded corners only.
### Dragon jet
When a red dragon fires and Relit is on, `Game_render::note_dragon_breath` records the aim and the travel time and the fireball sprite is skipped; `Dragon_fire` carries the jet's endpoint, front, tail and age to the air pass, and two point lights ride the jet. The missile still travels and hits as before. Upstream's hook tests `weapon == 857` in `effects.cc`; ours has no shape number and relies on the attacker being a dragon of the `dragon` rows (a red dragon fires nothing else). `Relit_sounds::dragon_jet` is not ported.
### Mist trails (#15)
In a cave with the mist effect on, the Avatar and the party leave a trail in the low mist: a head that follows the feet and a tail that follows more slowly (`Mist_trail`).
### The Guardian's face (#21) and the explosion hang (#9)
See the two commits for the usecode side (`usecode/conversation.cc`). #9 is on in every mode; #21 only with Relit on, so Classic and Shaded are unchanged. `Effects_manager::can_wait_for_sprites()` replaces `has_active_sprites()`; `tests/nested-usecode-conversation.sh` has the `--h-nested 3` mode that reproduces the state.
### Relief (light follows the shape of things)
Upstream's v0.3.0 headline feature. The lighting pass used to see every object as a box. Now a sprite's own pixels give it a depth and a normal, so a table's top, a barrel's belly, a roof's pitch and a lamp's bowl catch light by their form.
**What runs where.** The passes are pure functions of explicit inputs (rule 12) in `imagewin/relit/relief/*.h`: `CreatureDepth::build` makes a depth and normal map from a frame's pixels and a profile name (the `Relief` enum, `relief/profiles.h`); `CreaturePose::stamp` writes it into the G-buffer. `relit::GroundScope` (around each object's paint in `relit_stamp.cc`) finds the profile for the object being painted; `relit::PoseScope` (in `Shape_frame::paint_rle` and its two siblings) hands the map to `Image_buffer8`, whose sprite writer (`ibuf8.cc`) stamps it span by span; with no G-buffer, which is every frame with Relit off, both scopes return at once and the writer does nothing. `soil_relief` (cobbles, boards, carpets, joined ground) and `Roof_lighting::apply` (pitched roofs) run on the upload copy of the planes in `Light_renderer::upload`, on the CPU, before the planes go to the GPU. Roofs come from `relit_collect.cc`: four-tile roof pieces, not in Classic, not underground.
**Data, not numbers (rule 3).** Upstream decides "this shape is a cask, that one a harp" in `switch` statements on shape numbers, about 450 of them, and in a few `if (shape == N)` lines. None is copied. A throwaway program that includes upstream's headers asked every function for shapes 0-1499 and frames 0-255 in each game, and the answers are the oracle `tools/sir/relit-sync/relief-dump-v032.txt`. `tools/sir/relit-sync/gen_relief_rows.py` compresses it into rows between BEGIN and END lines at the end of the `[bg]` and `[si]` sections of `data/hd_lights.txt` (`--check` regenerates and compares; no write). A row is `relief <family> <value> <shapes> <frames>`: shapes are numbers and ranges, frames `*` or a list, and `/32` after a list stands for the list with each rotation bit (32, 64 ... 224). `Relief_table` (`relief/table.h`) parses and looks up; the loader's `relief` command calls it.
| Family | Answers | Values |
|---|---|---|
| `ground` | `profile_for`'s first half: which loose objects have a relief (furniture, props, weapons, armour, fires, remains, trees, ...) | a `Relief` name |
| `late` | `profile_for`'s rest, after the engine's own body-shape test: prone bodies, stones | a `Relief` name |
| `vehicle` | pieces of ships and wagons | a `Relief` name |
| `fixture` | furniture that carries a light | `Fixture` |
| `building` | walls, doors, windows, fences, pillars by shape; `None` means "listed, no relief" | a `Relief` name |
| `decal`, `spectral`, `plank` | dust and soot; ghosts made of palette transforms; objects that are boarded floors | `yes` |
| `floor` | the finish tag of a flat tile (cobbles, carpet, planks, the Black Gate pavers) | `cobble`, `carpet`, `plank`, `Slab` ... `CutSW` |
| `roof` | the covering of a four-tile roof piece | `Plain`, `Clay`, `Slate`, `Wood`, `Thatch` |
| `sign` | shop signs, street boards and posts | `Post`, `Thin_post`, `Board_east`, `Board_south` |
A game's rows are the ones in its section, so a game with no rows (or a patch folder `hd_lights.txt` without them) has no relief at all, and stock rendering is unchanged. The oracle test (`relit_relief_test`) loads both sections and compares every family, shape and frame: 2 games x 10 families x 1,500 shapes x 256 frames. It also checks that the parser refuses a bad family, value, shape, frame or `/32`.
**Round trip.** `relit_relief_test` fails if any row is wrong; the oracle came from upstream's own code. A different release is regenerated by running the dump again on that tag and replacing the oracle (the dump program is not in the repo; it is 60 lines that include `relief/creature-depth.h`, `paving.h` and the extracted `profile_for`/`building_profile` text, and print `family game shape value frames`).
**Left out, with reasons.**
- Creature poses (the alligator, the Wisp, the cyclops): shape-keyed art synthesis, and the cyclops needs creature motion, which is not ours. `actor_relief` and `actor_profile` are gone.
- The giant tree (`giant-map.h`, `giant-tree.h`) and the gold scatter (`tree_gold`): one Black Gate tree and one map position hard-coded. The crown test in `Object_stamp` is `height > 1` without upstream's `|| shape == 643`.
- Effect depth (`effect-depth.h`) and mountain depth (`mountain-depth.h`): they write the extra channels of the packed effects texture, which this tier does not have (`effects_tex` stays R8, FEAT-002). The upload block's packed-effects branches are not ported.
- Wildlife (`rook-*.h`) and the roof perches (`Roof_lighting::birds` stays empty).
- The RGB-D export (`rgbd_export.h`).
- Fixture light placement (`Light_for`, `locate_light`: a lamp's light sits where the lamp is in the art). It needs the `fixture` rows (present) and a rewrite of our light collection, which is a later round.
- Raised land under roofs (`land` in upstream's roof pieces): terrain raising is not ported, so it is 0.
**Frame labels.** `furniture-depth.h`'s `food_height` switched on frame numbers of the one food sheet; the numbers are now `food_form()`, a table of 32 enumerators, so no `case N:` is left in `imagewin/relit`.
## Data formats and config keys
| | |
|---|---|
| `hd_lights.txt` | New row command `relief <family> <value> <shapes> <frames>` (see "Relief"; generated rows, do not edit by hand). New row command `shut_frames <shape> <frames>`. `snowcap` also gives a stone base. `patch` and `material <shape>:<frame> <kind>` already existed. New rows in `[si]` only. Documented in the file's header comment. |
| Config keys | `config/video/hd_crt_ui` (yes) and `config/video/hd_crt_flat` (no), in `data/mui_config_keys.txt`; shown in the Advanced tab of the config editor. `hd_swing_motion` is not added. |
| Registry | Section 39 of `docs/sir/registry.md`. No exultmsg ids (the card reserved four for two Options rows, but `hd_crt` has no Options row). |
## Stock unchanged (rule 3)
- With Relit off nothing new runs: the CRT callback is only called from `Light_renderer::draw`; `crt_input_curve` stays 0; `note_dragon_breath` tests Relit before it reads any table; the new `Hd_object_table` code is under the Relit table; the `update_lighting` code is Relit's.
- The one deliberate difference with Relit off is #9: an explosion that starts a conversation no longer hangs.
- No shape, frame, quest, NPC or sound number is added to C++: `git grep -nE 'case [0-9]{2,}:|shape(num)? *== *[0-9]{2,}'` over `relit_*.cc`, `imagewin/relit` and the diff shows no new hit.
## Checks recorded (Mac, headless)
Mac build tree, Relit off (the GPU path is Windows/Vulkan only), at the renderer, shader and data step. The final numbers are the checks step's.
- `make -j6` and `make check`: 39 suites pass (the 38 baseline plus `relit_hdrows_test`); `relit_collect_test` has the new roof, cave and cache-key checks.
- `tools/mui/tests/run.sh`: 94 scripts, 0 fail (including `window-style.mui`). `textinput-run.sh`: 50 pass, 0 fail, 0 rule breaks. `tools/test/run-headless.sh 0x1E01` with the build-tree binary: 191 self-test lines, 0 FAIL.
- `tests/nested-usecode-conversation.sh`: 8 of 8.
- `python3 tools/mui/scan_config_keys.py --check`: ok. `python3 -m pytest tools/sir/relit-si/tests`: 25 passed.
- `tools/sir/check-feature.sh` against `sir-integration`: build files, exultmsg ids and identity pass. Against `origin/master` (CI's base): clang-format clean on changed lines and identity pass; the build-files and exultmsg items fail only for files and ids of earlier features.
- Stock unchanged: `imagewin/imagewin.cc` preprocessed (macOS flags) differs from `sir-integration`'s only in the guarded CRT hooks and the new struct members.

Relief step (FEAT-003), Mac build tree, Relit off:
- `make -j6` and `make check`: 42 suites pass (39 plus `relit_relief_test`, `relit_relief_depth_test`, `relit_rooflighting_test`).
- `relit_relief_test`: the rows equal the oracle for both games, all ten families, shapes 0-1499, frames 0-255; the parser refuses bad rows and a refused row changes nothing. A mutated row (`relief ground Altar 898 0-30`) makes it fail, as it should.
- `python3 tools/sir/relit-sync/gen_relief_rows.py --check`: the committed rows are what the oracle gives.
- `tools/mui/tests/run.sh`: 94 scripts, 93 with 0 fail at the first run; `smooth-walk.mui` failed one timing check (`gliding no got yes`) while the headless and text-input runs shared the machine, and passed twice alone (5 pass, 0 fail). `textinput-run.sh`: 50 pass, 0 fail, 0 rule breaks. `tools/test/run-headless.sh -e <build tree>/exult 0x1E01`: 191 self-test lines, 0 FAIL (as before the step).
- `python3 -m pytest tools/sir/relit-si/tests`: 25 passed. `scan_config_keys.py --check`: ok (no new keys).
- `tools/sir/check-feature.sh` against `sir-integration`: build files, exultmsg ids and identity pass. Clang-format flags 31 lines of `relit_frame.cc`'s `fill_rect` lambda (as before) and the `crt3[3]` line of `lightrender.cc`, where range mode and whole-file mode disagree; both files are whole-file clean, which is what CI checks for files upstream does not have.
- No new shape or frame number in C++: the `git grep` over `imagewin/relit` and `relit_*.cc` finds only `relit_data_test.cc`'s existing `star_shape` check.
## Timings against the budgets
To be measured on the PC by the checks step (rule 9b: presented-frame interval, no slower than Britannia Relit's own v0.3.2 build on the mean, p50 and p95; no frame over 500 ms; flat memory).
## Known problems and limits
1. **The GPU path cannot run on the Mac.** The shader, uniform and CRT changes have only been compiled here; the parity captures and a visible check are on the PC.
2. **The roof rule and the crystal ball were not seen running.** The rules are pure and tested; the render check is on the PC.
3. **Our `fix/relit-rain-upper-floors` branch is superseded** and can be deleted once this branch is merged.
4. **`hd_crt_flat` and `hd_crt_ui` have no Options row,** only the Advanced tab entry, like `hd_crt`.
5. **The `star` count for the ether light is ours,** not upstream's rewritten one, which needs a number of the SI void frames (it counts every void frame except frame 30 of shape 63 as stars). Only `void_view` is new.
6. **Relief was not seen running.** The depth passes are upstream's own, with their tests; the rows match upstream for every shape and frame; but the G-buffer path runs only on the PC, so how furniture, signs, roofs and floors look is for the PC check.
7. **A small per-span cost with Relit off.** Every RLE and fill span in `ibuf8.cc` now goes through the sprite writer, which returns at once without a G-buffer, and every RLE frame paint opens a `PoseScope` that returns at once. Pixels are unchanged; the cost is a branch or two per span. The rule 9 "0% without its data" check belongs to the batch's benchmark.
8. **Left out of the relief:** creature poses, the giant tree and gold scatter, effect and mountain depth, wildlife perches, the RGB-D export and fixture light placement (see "Relief").
## What's next
- A visible check of the relief on the PC: furniture, signs, roofs and boarded floors by day and by lamp light, with the `relief` rows on and removed (a patch folder file without them).
- Fixture light placement, effect and mountain depth once an RGB-D or packed effects texture exists, and the creature poses, if James wants them: each is a card of its own.
- The PC capture comparison and the rule 9b run.
- A visible check of the CRT with the interface, and of the dragon jet, on James's PC.
