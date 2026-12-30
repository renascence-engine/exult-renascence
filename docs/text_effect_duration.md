# Floating text duration (edition T)
Branch `fix/floating-text-duration`, cut from upstream `origin/master` 4533e1c4e. Card: `.agents/tasks/pm/cards/text-effect-duration.md`. Registry block: `docs/sir/registry.md` section 41 (exultmsg 0x1490-0x149F). Board row T-8. Installed in batch 30 (29 Dec 2026).
Stock Exult removes every floating text (`Text_effect`: barks, spoken lines over a head, item names) after exactly 10 ticks, whatever its length (si-restored #15, "messages disappear a bit too fast"). A tick is one standard game delay, so stock is about 1 to 2 seconds. A long line gets the same time as "Hi".
## How it works
`Text_effect::init` (`effects.cc`) reads the config key once, when the text is created, and stores the result in `end_ticks`. `Text_effect::handle_event` counts ticks and removes the text when `num_ticks == end_ticks` (it used to compare with the literal 10). Nothing else changes: the text is painted, moved and removed as before. Nothing runs per frame.
The maths is a pure header, `text_effect_ticks.h` (no game state, no SDL), so it can be tested alone. With `p` the key clamped to 100-400 and `n` the length in characters:
- `p = 100` (the default, or the key absent): 10 ticks for any `n`. Identical to stock.
- `p > 100`: `base = 10`, plus one tick for each 4 characters beyond 20 (rounded up), with `base` capped at 40. Then `ticks = base * p / 100`, capped at 120. A text never stays less than stock.
Examples: a 10-character text is 10 ticks at 100%, 20 at 200%. A 60-character text is 10 at 100%, 40 at 200% (base 20), and 80 at 400%. A very long text hits the 120-tick cap (about 12 to 24 seconds).
## Config key and ids
| Item | Value | Default | Notes |
|---|---|---|---|
| `config/gameplay/text_effect_duration` | integer percent, clamped to 100-400 | 100 (stock) | In `data/mui_config_keys.txt` (applies now, to texts created afterwards). Values below 100 act as 100. |
| Options row `engine/text_effect_duration` | "Floating text duration", 100% to 400% in steps of 25, 100% shown as "100% (stock)" | 100% | Engine tab (Gameplay), after "Sleep length". Label 0x1490, help 0x1491. Manifest row `engine/text_effect_duration` in group `game/pace`, cost free. The row has no Classic screen, so it keeps its own config key. |
Other ids, key actions, usecode intrinsics, save files and `flx.in` entries: none.
## Where it lives
The branch is cut from upstream, which has no Options model, key table, registry or exultmsg block for these, so the wiring is not on this branch:
- On the branch: `text_effect_ticks.h`, `effects.cc` and `effects.h` (the read, `end_ticks`, and a read-only `get_end_ticks()` accessor), `Makefile.am` (the header and the check test), this doc.
- In the fork-only wiring commit of the integration branch (`917f96ab2`, batch 30; `sir-integration` b4c83101b): the Options row (`gumps/Mui_options_model.cc`), the manifest row (`gumps/Mui_settings_manifest.cc`), the two exultmsg strings, the key table row, the registry block, and the headless scenario below.
## Tests
- `make check`: `text_effect_ticks_test` (`text_effect_ticks_test.cc`): `Ticks(n, 100) == 10` for every length from 0 to 500 (and for percentages below 100), growth with length above 100, never fewer than 10 ticks, never fewer ticks for a longer text, and the 120 cap with the percentage clamped to 400.
- Headless scenario `tools/mui/tests/text-effect-duration.mui` (integration only, run by `tools/mui/tests/run.sh`; rule 7b keeps it out of any upstream PR). It uses the selftest command `expect-text-effect-ticks CHARS TICKS`, which creates a real `Text_effect` and reads `get_end_ticks()`. Steps: key absent gives 10 ticks for 10 and 60 characters (stock); key 100 gives 10 for 60; key 200 gives 20 for 10 and 40 for 60; back to 100 gives 10 again.
## Timings against the budgets
Not a render or UI-widget change, so no frame budget applies (rules 9 and 10 are measured per batch). Cost is one config read and one integer calculation when a text is created. There is no per-frame work.
Batch 30 results (`.agents/tasks/batch30/batch-results.md`): the full Mui suite ran on a throwaway mod with the key absent and `text-effect-duration.mui` showed 10 ticks (stock). ASan+UBSan: no reports on the scenario. `leaks --atExit`: 3 leaks, 672 bytes, the same 3 that every other scenario reports on the base. clang-tidy: no bug-class finding in this branch's code.
## Known problems and limits
- Default 100 changes nothing, so a player who never opens the Options row sees the stock time. Release notes say #15 is only partly fixed until this engine ships.
- A text that is created while the key is 100 and shown after it changes keeps its old time (the key is read once, at creation).
- Texts are not kept inside the viewport. A text near the edge can run off-screen for longer. The clamp from the original proposal (`.agents/tasks/playtest-dec22/engine-15.md`) is not built.
- The 4-characters-per-tick rate and the caps are fixed in the header, not configurable.
## What's next
- A viewport clamp (`config/gameplay/text_effect_clamp`, default off) as its own card, when scheduled.
- Upstream candidate (a small bug-class fix): open a PR with the header, the two `effects` changes and no test files (rule 7b) once the PR count allows and James agrees.
