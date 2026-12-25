# Resurrect target (cheat)
Branch `feature/cheat-resurrect` (merged in batch 22, af980a9e4; tip 8d9508f6e). Card: `.agents/tasks/pm/cards/cheat-resurrect.md` (James, 12 Dec: "a cheat menu option to resurrect target"). Registry block: `docs/sir/registry.md` section 32 (ids 0x1390-0x139F). Edition T.
A cheat that raises a dead NPC, party or not, from three places. It works only with cheats enabled. With cheats off nothing changes, and no new setting, data file or config key exists.
## Why it is built this way
James asked for a way to revive a character who lay dead somewhere far off (the jester in the forest). Three things were already in Exult, so no new file, format or editor was added (policy rule 13): `Cheat::heal_party()`, the Game doctor and `Actor::resurrect()`. The per-NPC step of `heal_party()` was lifted into one function, `Cheat::resurrect_npc()` (`cheat.cc`), and every entry point calls it. The F2 screen calls it from `cheat_screen_actors.cc` (the `Resurrect` row), the key from `Cheat::resurrect_target()`, the themed window from the `revive` lambda in `gumps/Mui_cheats.cc`. Results are an enum, `Cheat::Resurrect_result` (`cheat.h`), turned into a message line by `Cheat::resurrect_message()`.

## What Exult already had (rule 13)
- `Cheat::heal_party()` raised dead party members: it moved the body to the Avatar and called `Actor::resurrect(body)`. That per-NPC step is now `Cheat::resurrect_npc()`, and `heal_party()` calls it, so there is one code path.
- The Game doctor (`gamedoctor.cc`, "Revive NPC") revives an NPC from its window. It is a repair tool with its own placement rules; the cheat does not replace it.
- `Actor::resurrect()` gives back the body's items, restores health to its maximum, clears the dead, poisoned, paralysed, asleep, protected, cursed and charmed flags, puts a party member back in the party, and stands the NPC up.
## The three entry points
| Entry point | How | Where the NPC appears |
|---|---|---|
| Key `Alt-R` (`resurrect_target`), in `data/si/defaultkeys.txt` and `data/bg/defaultkeys.txt` | A target cursor appears. Click a dead body. Esc cancels. | Where the body lies (a body in a container lands at the Avatar). |
| F2 cheat screen, NPC tool, `Resurrect` (key `R`) | Pick the NPC (Change NPC or Scroll NPCs), then `R`. | The body is moved to the Avatar's tile first, wherever it lay. |
| Themed Cheats window, Cheats > NPCs, buttons `Resurrect` and `Resurrect at home` | Select the dead NPC in the list. The buttons are on only for a dead NPC other than the Avatar. | `Resurrect`: body moved to the Avatar. `Resurrect at home`: body moved to the NPC's schedule spot for the current time. |
The window and F2 paths work when the body is far away (another town, another map): the body is found through `gwin->get_body()`, and if its superchunk has not been read yet the world is scanned, as the Game doctor does.
## What happens
1. Refused with a message line when cheats are off ("Cheats are off"), the object is not an NPC or is the Avatar ("Not an NPC"), the NPC is not dead ("Not dead"), or no body exists ("No body found"). Clicking something that is not a body says "That is not an NPC's body".
2. The body is taken out of any container, and moved to the chosen spot (not for the key: it stays where it lies).
3. `Actor::resurrect(body)` raises the NPC there, with items back and full health.
4. An NPC who is not in the party gets `update_schedule()` for the current three-hour period, so the schedule restarts: the NPC walks to, or is placed at, the spot the schedule gives. A party member follows the Avatar.
5. The message line says "<name> is alive again".
`Resurrect at home` uses the schedule list the NPC has (the engine's own lookup refuses dead NPCs, so the list is read directly). An NPC with no schedule, or in the party, is raised beside the Avatar instead.
## Limits and warnings
- It is a cheat: it checks no plot flag. Raising a character who died in the story (for example one killed in a quest scene) can confuse quests: their usecode may still treat them as dead, and flags set on death stay set.
- The Avatar (NPC 0) cannot be raised from here. Monsters with no NPC number are not NPCs and have no body that maps to one.
- A body that was destroyed (burnt, deleted with the cheat delete key) cannot be raised: "No body found".
## Code map
| Part | Where |
|---|---|
| Core, refusals, placement | `Cheat::resurrect_npc()`, `cheat.cc` |
| Schedule lookup for "at home" | `Schedule_in_force()`, `cheat.cc`. It copies the choice made by `Npc_actor::find_schedule_at_time`, which skips the dead, and returns none for a party member |
| Target cursor | `Cheat::resurrect_target()`, `cheat.cc`. Only `get_live_npc_num()` (the `Dead_body` override) gives a number, so the `static_cast<Dead_body*>` is made only for a body |
| Key action | `RESURRECT_TARGET` in `keys.cc`, `ActionResurrectTarget` in `keyactions.cc`, `Alt-R` in `data/si/defaultkeys.txt` and `data/bg/defaultkeys.txt` |
| F2 NPC tool | `cheat_screen_actors.cc`, placement `at_avatar` |
| Themed window | `gumps/Mui_cheats.cc`, buttons `cheats.npc.resurrect` and `cheats.npc.resurrect_home`, enabled only for a dead NPC other than the Avatar |
| Party heal | `Cheat::heal_party()` calls `resurrect_npc(..., at_avatar, body)`. The review notes one change: a member who did not rejoin the party now also gets a schedule (cheats on only) |

## Data formats and config keys
None. There is no data file, no config key (nothing for `mui_config_keys.txt`), no usecode intrinsic, no flx entry and no save-file change. The cheat works from the live game state. The only data additions are the strings and key bindings below.

## Strings and keys
Ids 0x1390 "Resurrect", 0x1391 its help, 0x1392 "%s is alive again", 0x1393 "Not dead", 0x1394 "No body found", 0x1395 key text "Resurrect target", 0x1396 "That is not an NPC's body", 0x1397 "Resurrect at home", 0x1398 "Cheats are off", 0x1399 "Not an NPC". They sit in the registry block 0x1390-0x139F (`docs/sir/registry.md` section 32; the card records the move from 0x1340, which party-formation uses). `data/exultmsg.txt` is appended to, nothing reordered. Key action `RESURRECT_TARGET`, default `Alt-R`; no other default used it.

## Stock unchanged
With cheats off, `resurrect_npc()` returns `cheats_off` before touching anything, and `resurrect_target()` returns at once. `heal_party()` makes the same move and resurrect calls as before. The F2 NPC tool does gain a `Resurrect` row (`R`, review), which needs cheats on. The card's plan said Classic F2 would get no new control; the shipped F2 row differs from it. The regression script confirms the refusal with cheats off.

## Tests and recorded results
- `tools/mui/tests/cheat-resurrect.mui` (run by `tools/mui/tests/run.sh`): kills a non-party townsperson (NPC 67, 169 tiles from the Avatar), checks the refusals (alive, the Avatar, a bad number, cheats off), raises her at the Avatar, at home and in place, and raises her through the themed window's two buttons. Each time it expects alive, the body gone, her place (near the Avatar or within 3 tiles of her schedule spot) and her schedule for the time of day. Card record: 36 pass, 0 fail.
- Selftest commands added for it: `cheats-enabled`, `npc-kill`, `expect-npc-body`, `resurrect-npc`, `expect-npc-schedule`, `expect-npc-home` (`gumps/Mui_selftest.cc`).
- Review (APPROVED, three commits at first review): `make check` 11 tests pass; `textinput-run.sh` 50/0; `run-headless.sh 0x1E01` PASS. In that run one `batch10-combined` first-paint check failed at 62 ms against 40 ms, at machine load 20-50, and the review judged it unrelated.
- CI on the head 8d9508f6e: Format check, ci-linux, ci-macos, ci-windows and ci-msvc green (card, 13 Dec). The last commit moved the self-test commands to a third chain because MSVC hit error C1061 (nesting limit).
- Batch 22 integration review: APPROVED, ASan+UBSan zero reports, render and UI budgets met. Its note on leaks is that new scripts show only stock teardown and `Dead_body` objects.
- Batch 25 leak scenario count for `cheat-resurrect`: 7, the same as batch 24 (`.agents/tasks/batch25/batch-results.md`).

## Timing and sanitisers
A click or key press does one body move and one resurrect, plus a world scan only when the body's superchunk is unread (`Game_doctor::scan_world()`). No per-frame work, no thread, no render change, so no per-feature budget run was made. No timing figure for the scan was recorded. The batch-wide budgets for batch 22 are in its review (met).

## Known problems and limits
- It is a cheat: it checks no plot flag. Raising a character who died in a story scene can confuse quests: usecode may still treat them as dead, and flags set on death stay set.
- The Avatar (NPC 0) and monsters with no NPC number cannot be raised.
- A body that was destroyed (burnt, or deleted with the cheat delete key) gives "No body found".
- The key path and the F2 button have no scripted test (review note). The window path and `resurrect_npc()` are tested.
- For `at_avatar` the body keeps map -1 (its own map), as `heal_party()` always did; `Actor::resurrect()` places the NPC in the active map (review note).
- The world scan on a far-off body has no recorded timing.
- The themed window is Edition-only, so the feature is not upstream-bound as it stands.

## What's next
- A scripted test for the `Alt-R` key and the F2 `R` button.
- A recorded timing for the world scan on a far-away body.
- Possible upstream PR of the `Cheat::resurrect_npc()` extraction and a one-key F2 action, only after James's OK (card, "Upstream plan"). Nothing else is planned; resurrecting monsters is not.
