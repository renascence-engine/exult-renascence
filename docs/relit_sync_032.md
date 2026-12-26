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
| (relief) | "Light follows the shape of things" | **Later step; see the end of this doc.** | |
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
## Data formats and config keys
| | |
|---|---|
| `hd_lights.txt` | New row command `shut_frames <shape> <frames>`. `snowcap` also gives a stone base. `patch` and `material <shape>:<frame> <kind>` already existed. New rows in `[si]` only. Documented in the file's header comment. |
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

## Timings against the budgets
To be measured on the PC by the checks step (rule 9b: presented-frame interval, no slower than Britannia Relit's own v0.3.2 build on the mean, p50 and p95; no frame over 500 ms; flat memory).
## Known problems and limits
1. **The GPU path cannot run on the Mac.** The shader, uniform and CRT changes have only been compiled here; the parity captures and a visible check are on the PC.
2. **The roof rule and the crystal ball were not seen running.** The rules are pure and tested; the render check is on the PC.
3. **Our `fix/relit-rain-upper-floors` branch is superseded** and can be deleted once this branch is merged.
4. **`hd_crt_flat` and `hd_crt_ui` have no Options row,** only the Advanced tab entry, like `hd_crt`.
5. **The `star` count for the ether light is ours,** not upstream's rewritten one, which needs a number of the SI void frames (it counts every void frame except frame 30 of shape 63 as stars). Only `void_view` is new.
## What's next
- The relief step: furniture, props, trees, roofs, creatures and effects take light by their form, with every shape-keyed `switch` converted to data rows.
- The PC capture comparison and the rule 9b run.
- A visible check of the CRT with the interface, and of the dragon jet, on James's PC.
