# SIR number registry

Every number space that the Exult SIR Edition and Serpent Isle Restored add to Exult is allocated here, one block per feature. A feature may use only its own block. To use a number outside it, add or extend the block in this file first (in the feature's own branch, in a commit before the code that uses it). `tools/sir/check-feature.sh` reads the machine-readable block at the end of this file.

Verified on 28 Nov 2026 against upstream `origin/master` (`656700524`), `sir-local-preview` (`fc4b8d29b`), `sir-soundscape` (`bfe38130c`), and the feature and pr branches named in section 8. Upstream means `origin/master`.

Contents: 1 exultmsg.txt ids, 2 key actions, 3 usecode intrinsics, 4 config keys, 5 flx.in entries, 6 data files, 7 save-file names, 8 branches checked, 9 how to add a block.

---

## 1. `data/exultmsg.txt` string ids

Upstream uses 0x500 to 0xB1A. The highest upstream id is 0xB1A (`UIOptions_gump.cc`, 0xB00-0xB1A). Upstream's own gaps are left alone: the SIR blocks below sit in 0x6D0-0x6DF, 0x859-0x85A and 0xC00 upward. Upstream has one duplicate id, 0xA3F; it is not ours. 0x5DB-0x5EF is reserved for upstream: open PR #1042 takes 0x5DB-0x5E4 and moves 0x5E0-0x5E7 to 0x5E8-0x5EF, and #1017 takes 0x5DB. Never allocate there.

The ids below are "observed use": they were read from `sir-local-preview` and are kept as they are, so nothing already installed or already in an upstream PR moves. Ids of different features interleave inside 0xDC0-0xE4F (see the notes), so the blocks are listed by exact range, not by file section.

| Feature | Ids | Observed use |
|---|---|---|
| dynamic-list-widget | 0x6D0-0x6DF | 0x6D0-0x6D5 list gump text. 0x6D6-0x6D8 Containers option (moved from 0x5DC-0x5DE by fix/exultmsg-ids-1042, 2 Dec, to clear upstream #1042). 0x6D9-0x6DF free. |
| quest-journal | 0x85A, 0xE27-0xE3F, 0xE4B-0xE4F, 0xE90-0xE9F, 0xEB0-0xEBF | 0x85A is the `QUEST_JOURNAL` key action text. 0xE27-0xE3F window, 0xE4B-0xE4F help, 0xE90-0xE9A window and messages (0xE97 is read by `ActionQuestJournal`). 0xEB0-0xEB7 journal hints (`feature/journal-hints`: Hints heading, option label and help, Hint 1, Hint 2, Solution, Click to reveal, Reveal the one above first). 0xE9B-0xE9F and 0xEB8-0xEBF free. |
| shaded-light | 0x859, 0xD95-0xDBF, 0xDFF-0xE22 | 0x859 `SHADED_LIGHT_VIEW` key action text. 0xD95-0xDA6 brightness, shadows, night tint rows (moved here by `c766d3df9`; corrected from 0xD98 on the C6 rebuild: the rows start at 0xD95). 0xDFF-0xE22 sun, roof cover, coloured light, weather light rows. 0xDA7-0xDBF free. |
| modern-ui | 0xC00-0xD3F, 0xDC0-0xDC5 | 0xC01-0xC0A themed menus and `MENU_STYLE`, 0xC10-0xC1F game menu, 0xC20-0xC3A Options window, 0xC40-0xCC5 Options help, 0xCC6-0xD3F themed cheat window and early rows. Block ends at 0xD3F. |
| game-doctor | 0xD40-0xD93 | 0xD45 is the `GAME_DOCTOR` key action text. Free: none seen, 0xD93 is the last row. |
| container-list-view | 0xD94 | The themed Options row for the container view (one id; 0xD95-0xD97 belong to shaded-light). |
| modern-dialogue | 0xDC6-0xDCF, 0xDF9-0xDFE | 0xDF9-0xDFE conversation size and text size rows. Free: 0xDC6-0xDCF. The conversation text 0xDC0-0xDC5 is part of modern-ui (PR #1082 carries the themed conversations). |
| key-bindings | 0xDD0-0xDF8 | Key bindings editor. |
| sound-map | 0xE23-0xE26 | "Sound effects: Original / Mod version" Options row. Wiring only: it is in `sir-local-preview` (`cb7e02cc5`) and not in `feature/sound-map`. |
| party-inventory | 0xE40-0xE4A, 0xE50-0xE8F | 0xE40-0xE4A item categories. 0xE50 is also the `INVENTORY_SCREEN` key action. 0xE50-0xE68 and 0xE70-0xE7C used. |
| soundscape | 0xEA0-0xEAF | Only in `sir-soundscape`: 0xEA0-0xEA7 used (Ambience rows). |

Planned (free) blocks. All are above every observed id. Take the whole block when the feature card is approved.

| Feature | Ids | Notes |
|---|---|---|
| shortcut-bar | 0xEC0-0xEFF | 64 ids. Renamed from tools-bar on 30 Nov (section 15). |
| paperdolls | 0xF00-0xF3F | Modern paperdoll and ring slots. |
| readable-books | 0xF40-0xF7F | Books, scrolls and journal view. |
| presets | 0xF80-0xFBF | Faithful, Enhanced, Modern. |
| controller | 0xFC0-0xFFF | Gamepad, radial menu. |
| tts | 0x1000-0x103F | Read-aloud. |
| ui-consistency | 0x1040-0x10BF | Tree widget and standard strings. 0x1040-0x107C used on the C6 rebuild; widened from 0x1040-0x107F to 128 ids. |
| sound-categories | 0x10E0-0x10FF | 32 ids: five volume category names, five help lines, the "Volume by type" group label. |
| runtime-ttf | 0x10C0-0x10DF | 32 ids: option label, help line, font choices. |
| weather-cheat | 0x1100-0x111F | 32 ids: the Weather & time group of the cheat window (0x1100-0x111A used). |
| weather-drops | 0x1120-0x113F | 32 ids: larger rain and snow rows (0x1120-0x112C used). |
| (free) | 0x1140-0x114F | Left free; the earlier living-settlements proposal (0x1110-0x114F) overlapped weather-cheat and weather-drops and is withdrawn. |
| cloud-pass | 0x1150-0x115F | 16 ids (proposed, card `cloud-pass`). |
| valuables-purse | 0x1160-0x116F | 16 ids: the purse row's `%s (%d)` format (0x1160). |
| living-settlements | 0x1170-0x11AF | 64 ids (proposed, moved from 0x1110-0x114F on 1 Dec; none of the settlements UI is designed). |
| (free) | 0x11B0-0x11BF | Left for the next shortcut-bar or Screens need. |
| live-windows | 0x11C0-0x11CF | 16 ids: the themed Options row "Pause while windows are open" (0x11C0) and its help (0x11C1). |
| world-map | 0x11D0-0x11EF | 32 ids (section 18). |
| void-fill | 0x11F0-0x11FF | 16 ids (section 20). |
| cheat-npc-names | 0x1200-0x120F | 16 ids: 0x1200 "unused", the tag after a free NPC slot in the cheat window's NPC lists (`fix/cheat-npc-names`). |
| smooth-movement | 0x1250-0x125F | 16 ids: 0x1250 Options row "Smooth walking:", 0x1251 its help (`feature/smooth-movement`, section 21). |
| smooth-zoom | 0x1260-0x126F | 16 ids: 0x1260 Options row "Smooth zoom", 0x1261 its help (`feature/smooth-movement`, section 21). |
| options-reorg | 0x1270-0x12BF | 80 ids: 0x1270-0x1297 used (section and group labels, preset and window-style rows, cheat groups); 0x1298-0x12BF free (`feature/options-reorg`, section 22). |
| audio-mix | 0x12F0-0x12FF | 16 ids: 0x12F0 Options row "Music crossfade and stings", 0x12F1 its help, 0x12F2 row "Sound direction and distance", 0x12F3 its help (`feature/audio-mix`, section 24). 0x12C0-0x12E9 are in use in `sir-integration` by the codex wiring (`0527b74a1`) and are not in this table yet. |
| sun-tint | 0x1210-0x121F | 16 ids: the Options rows "Sun tint", "Tint strength", "Fade light changes" and their help lines (`feature/sun-tint`, section 25). The card's proposed 0x1260-0x126F is smooth-zoom's. |
| cheat-resurrect | 0x1390-0x139F | 16 ids: 0x1390 "Resurrect" (button and F2 label), 0x1391 its help, 0x1392 "%s is alive again", 0x1393-0x1399 the other result messages, the key action text and "Resurrect at home" (`feature/cheat-resurrect`, section 32). 0x139A-0x139F free. The card's 0x1340-0x134F is party-formation's (0x1340-0x135F). |
| ui-text-size | 0x13A0-0x13AF | 16 ids: 0x13A0 Options row "Text size", 0x13A1 its help (`feature/ui-font-size`). 0x13A2-0x13AF free. |
| (in use, not registered) | 0x12C0-0x12E9 | Used by the codex (Bestiary, Library, item tooltips) in `data/exultmsg.txt`; its block still needs a row here. |
| gpu-scaling | 0x1240-0x124F | 16 ids: 0x1240 Options row "GPU scaling", 0x1241 its help, 0x1242 "Automatic", 0x1243 "Off" (`feature/gpu-scaling`, section 28). |
| journal-no-data | 0x13E0-0x13EF | 16 ids: 0x13E0 "This game or mod has no quest data yet.", 0x13E1 "No Bestiary data for this game yet.", 0x13E2 "No Library data for this game yet." (`fix/journal-no-data`, section 35). 0x13E3-0x13EF free. |
| (unassigned) | 0x1220-0x123F, 0x12EA-0x12EF, 0x1300 and above | Next block goes here (gpu-scaling's card proposes 0x1240-0x124F). |

Free blocks below 0xEB0 inside the used area (0xDA7-0xDBF, 0xE9B-0xE9F, 0xEA8-0xEAF) belong to the feature named in the tables above. 0xE98 and 0xE99 are read by `ActionQuestJournal`; they stay with quest-journal.

Notes on interleaving in `sir-local-preview` (kept, not moved): the key bindings section in the file holds the conversation rows (0xDF9-0xDFE), the lighting rows (0xDFF-0xE22) and the sound row (0xE23-0xE26); the party inventory section holds the item categories (0xE40-0xE4A) before the quest rows 0xE4B-0xE4F. When the wiring commits of C9 are written, each feature's ids move to its own section header in the file; the numbers do not change.

---

## 2. Key actions

A key action's number is the id of its description string in `exultmsg.txt` (fourth column of `ExultActions[]` in `keys.cc`), taken from the feature's own block in section 1. Upstream's mapedit and debug key actions occupy 0x850-0x858 (0x856 is used twice upstream, by `TOGGLE_BBOXES` and `PERF_METRICS`).

| Key action | Id | Feature | Type |
|---|---|---|---|
| `SHADED_LIGHT_VIEW` | 0x859 | shaded-light | cheat |
| `QUEST_JOURNAL` | 0x85A | quest-journal | normal |
| `MENU_STYLE` | 0xC03 | modern-ui | normal |
| `GAME_DOCTOR` | 0xD45 | game-doctor | cheat |
| `INVENTORY_SCREEN` | 0xE50 | party-inventory | normal |
| `WORLD_MAP` | 0x11D0 | world-map | normal |
| `WORLD_MAP_PIN` | 0x11D1 | world-map | normal |

Free in the upstream-adjacent range: 0x85B-0x85F (held for the next small cheat or debug key action; take one by adding it to the feature's block here). Larger features take their key actions from their own block (tools-bar 0xEC0 and up, and so on).

---

## 3. Usecode intrinsic numbers

The intrinsic tables are separate per game, and the SIR rows are not at the same index in each. Upstream fills the BG and SI beta tables up to 0xE4 (`get_shape_flag`) and the SI table up to 0xE5 (`get_shape_flag`); the SIR rows start directly after.

| Intrinsics | BG (`bgintrinsics.h`) and SI beta (`sibetaintrinsics.h`) | SI (`siintrinsics.h`) | Feature | Names |
|---|---|---|---|---|
| list widget | 0xE5-0xEB | 0xE6-0xEC | dynamic-list-widget | `set_list_rows`, `set_list_row`, `get_list_selection`, `set_list_selection`, `get_list_count`, `get_list_object`, `open_gump` |
| game doctor | 0xEF-0xF5 | 0xF0-0xF6 | game-doctor | `get_flag_number`, `get_flag_by_name`, `set_flag_by_name`, `doctor_find_npcs`, `doctor_find_items`, `doctor_dump`, `doctor_checkup` |
| palette mood | 0xEC | 0xED | mod-palettes (Part A, upstream-bound) | `set_palette_mood`. Provisional: the upstream PR takes whatever number upstream assigns (next free is BG 0xE5 / SI 0xE6 at `c280e76db`, which this registry already gives to the list widget), and the Edition renumbers its copy to match once upstream decides. |
| light dim | 0xED | 0xEE | mod-palettes (Part B, Edition only) | `set_light_dim`. Reserved, not built. |
| world map | 0xF6-0xF8 | 0xF7-0xF9 | world-map | `world_map_reveal_area`, `world_map_reveal_place`, `world_map_reveal_quests` (section 18; the SI Beta table follows the BG numbers) |
| free | 0xEE, 0xF9-0xFF | 0xEF, 0xFA-0xFF | | |

BG and SI numbers differ by one for the list widget; both tables are checked on each branch that adds an intrinsic (`pr/framework-list-widget`, `pr/troubleshooting`). Any new intrinsic must be added to all three tables and listed here with its number in each.

Planned: no feature has claimed an intrinsic yet. When one does, take the first free number in each table, in feature order: tools-bar, readable-books, presets.

---

## 4. Config keys

| Prefix or key | Feature | Default | Notes |
|---|---|---|---|
| `config/video/sun_tint/{enabled,strength,fade}` | sun-tint | no, 60, yes | `enabled` yes or no (off: identical to stock). `strength` 0-100, how far the ramp's colours go. `fade` yes or no, the 0.6 s lamp and spell light fade, only while `enabled`. |
| `config/video/roof_map/weather`, `config/video/lut/{file,strength}`, `config/video/moons/{enabled,shadows}` | relit-session-a | no; none, 100; no, yes | `roof_map/weather` keeps rain and snow off sheltered tiles. `lut/file` names a look (`<PATCH>/luts/NAME.cube` or bundled), `strength` 0-100. `moons/enabled` turns on the Black Gate moons, `shadows` lets roofs block moonlight. Each in `data/mui_config_keys.txt`. |
| `config/video/palette_rules/{enabled,dim/max}` | mod-palettes | yes, 100 | `enabled` yes or no; with no `palette_rules.txt` nothing changes whatever it says. `dim/max` is the player's limit on how much darker than stock the rules may make a palette, percent 0-100 (100 = no limit). Upstream has no themed Options window: config only upstream (a stock Options gump row was judged not small, see the card); the Edition Options row is a later wiring item. |
| `config/video/shaded_light/dim/{enabled,max}` | mod-palettes (Part B) | yes, 100 | Reserved for the Edition's local dimming; `max` is meant to be the same limit as `palette_rules/dim/max`. |
| `config/video/shaded_light/*` (39 rows in `mui_config_keys.txt`, including `sun/*` and `weather/*`) | shaded-light | `enabled` per bundled table | Also `config/video/shaded_light_grid`. |
| `config/audio/effects/mod_sounds` | sound-map | yes | Default yes is allowed because with no `sound_map.txt` nothing changes. |
| `config/audio/categories/{combat,interface,ambience,world,magic}` | sound-categories | 100 | Percent 0-100. Default 100 leaves every sound unchanged. |
| `config/audio/crossfade/enabled` | audio-mix | no | yes or no. Music fades between the states in `music_states.txt`, and its stings play. |
| `config/audio/positional/enabled` | audio-mix | no | yes or no. Effects pan and fade by the model in `positional_sound.txt`. |
| `config/video/ttf/{enabled,sans,serif}` | runtime-ttf | no, empty, empty | `enabled` yes or no. `sans` and `serif` are optional face path overrides. |
| `config/audio/soundscape/{enabled,background,volume}` | soundscape | yes, soundscapes, 70 | Only in `sir-soundscape`. Defaults are not "off": see the card. |
| `config/gameplay/quest_journal_show_all` | quest-journal | no | |
| `config/gameplay/quest_journal_hints` | quest-journal (journal-hints) | no | Hint 1, Hint 2 and Solution entries in the Quest Journal, from `<PATCH>/quest_hints.txt`. |
| `config/video/worldmap/{enabled,quest_markers,detail}` | world-map, worldmap-hires (`detail`) | no, yes, yes | `enabled` is off until a playtest. `quest_markers` hides the markers only. `detail` (worldmap-hires) turns the high-detail Modern map on or off; off restores the picture of batch 24. All keys go in `data/mui_config_keys.txt`. |
| `config/video/void_fill` | void-fill | no | yes or no. One key; the tuning is in `<PATCH>/void_fill.txt`. |
| `config/video/environment/{enabled,fade_tiles,dump_dir}` | environment-foundation | no, data, empty | `enabled` yes or no (turns on the occlusion grid and the tables). `fade_tiles` 0-8 overrides the data file's roof fade width. `dump_dir` is a debug key for headless scripts only (no Options row; listed for the settings manifest). |
| `config/gameplay/smooth_walking` | smooth-movement | no | yes or no. A single `config/gameplay` key (existing exception, beside `smooth_scrolling`). |
| `config/video/smooth_zoom` | smooth-movement | no | yes or no. The regions are in `<PATCH>/zoom_regions.txt`. |
| `config/gameplay/container_view` | dynamic-list-widget | classic | |
| `config/gameplay/dialogue_style`, `dialogue_text_size`, `dialogue_auto_advance`, `conversation_scale` | modern-dialogue | | |
| `config/gameplay/menu_style`, `menu_scale`, `menu_journey_sort`, `menu_journey_view` | modern-ui | classic | |
| `config/gameplay/ui_text_scale` | ui-font-size | 100 | Percent, 60-150. A single `config/gameplay` key beside `menu_scale` (existing exception). 100 is today's size. |
| `config/video/ui/{conversations,gumps,hud_gumps,modal_gumps,mouse_pointer,text_effects,text_gumps}` | modern-ui | | 13 rows under `config/video/ui` in the key table, some upstream (`width`, `height`, `scale_method`, `universal`). |

Rules: a new feature takes `config/<section>/<feature_name>/...` (a sub-prefix of its own) and adds the key to `data/mui_config_keys.txt` (checked by `tools/mui/scan_config_keys.py --check`). The two existing exceptions are single keys in `config/gameplay/` for historical reasons. Planned prefixes: `config/video/toolbar/*`, `config/gameplay/paperdoll/*`, `config/gameplay/books/*`, `config/gameplay/preset`, `config/input/controller/*`, `config/audio/tts/*`.

---

## 5. `flx.in` entries (bundled data)

Entries are appended; the position in `flx.in` is the flx index, so merging order matters (append only, and run the data build after every merge).

| File | Entries added | Feature |
|---|---|---|
| `data/flx.in` | `mui_fonts.vga`, `mui_ultima.thm`, `mui_modern.thm`, `mui_config_keys.txt` (in this order, after `./fonts/font_map.txt`) | modern-ui |
| `data/bg/flx.in` and `data/si/flx.in` | after upstream's `global_flags.txt`: `shaded_light.txt` (shaded-light), `doctor_rules.txt` (game-doctor), `item_categories.txt` (party-inventory), in this order | |
| `data/flx.in` | `tts_pronounce.txt` (tts, batch 14) after `controller_map.txt` (controller) | |
| `data/si/flx.in` | `worldmap_si.txt` (world-map, batch 10) after `shortcut_items.txt` (tools-bar); `worldmap_poi_si.txt` (world-map, batch 14) after `worldmap_si.txt` | |

Sources and the data makefile: `data/Makefile.am` and `msvcstuff/vs2019/data/data.vcxproj` list the same files. `shaded_grid` tables are compiled in (`shadedgrid_data.h`) and read from `<STATIC>/shaded_grid.txt` or `<PATCH>/shaded_grid.txt` when present; they are not in `flx.in` yet (to do in the shaded-light card).

Planned: `item_categories` for Black Gate is in the bg flx already. New data files from tools-bar, paperdolls and presets append after `item_categories.txt`.

---

## 6. Data files read from the patch folder (`<PATCH>`)

| File | Feature | Missing means |
|---|---|---|
| `sound_map.txt`, `sfx/NNN.wav` | sound-map | stock sounds |
| `soundscape.txt`, `soundscape/*.ogg` | soundscape | no ambience |
| `music_states.txt` | audio-mix | no states, fades or stings; read only when `config/audio/crossfade/enabled` is on |
| `positional_sound.txt` | audio-mix | stock panning and fall-off; read only when `config/audio/positional/enabled` is on |
| `quests.txt` | quest-journal | no quest log, nothing read or saved |
| `void_fill.txt`, `void_fill.msk` | void-fill | no fill, nothing read unless the option is on |
| `zoom_regions.txt` | smooth-movement (smooth zoom) | no zoom, nothing read unless the option is on |
| `environment.txt` | environment-foundation | no regions, windows or material classes; read only when the option is on |
| `quest_places.txt` | world-map | no quest markers and no named places; the fog and the pins still work |
| `worldmap_si.txt`, `worldmap_si.png` | world-map | bundled table; the game's own map picture |
| `worldmap_poi_si.txt` | world-map (batch 14) | bundled rules for the automatic points of interest |
| `item_categories.txt` | party-inventory | bundled table |
| `doctor_rules.txt`, `global_flags.txt` | game-doctor | bundled table |
| `shaded_light.txt`, `shaded_grid.txt` | shaded-light | bundled table |
| `sun_tint.txt` | sun-tint | no tint (the option is off); bundled ramp in `exult.flx` when on without a file |
| `palette_rules.txt` | mod-palettes | stock palettes, no rules read (the file may also carry `dim=` for Part B) |
| `gump_info.txt` section `gump_theme` | themed-gumps | stock gump skin |

---

## 7. Save-file names

| File | Written by | Rule |
|---|---|---|
| `<GAMEDAT>/questlog.txt` | quest-journal | Written only when the game has a `quests.txt`. |
| `<GAMEDAT>/qhints.txt` | quest-journal (journal-hints) | Revealed journal hints, one `id, rank, mask` line per quest stage. Written only when at least one hint was revealed; the flex or zip entry is added only when the file exists (no empty placeholder), so a save without reveals is byte-identical. Stock Exult ignores the entry. |
| `<GAMEDAT>/worldmap.dat` | world-map | Written only when `config/video/worldmap/enabled` is on and something was discovered or pinned. The flex entry is added only when the file exists (no empty placeholder), so a save made with the option off is byte-identical to one without this feature. Stock Exult ignores the entry. |
| `gamewin.dat` (weather block appended) | weather-in-saves | Written with the existing gamewin data; not written to `initgame.dat`. |
| `gamewin.dat` (palette mood byte appended after infravision) | mod-palettes | One byte, written only when the mood is non-zero, so a stock save is byte-identical. Stock Exult ignores the trailing byte. |
| save header play time (`gamedat.cc`, `Newfile_gump.h`) | play-time-in-saves | Extends the existing header. |
| `<SAVEGAME>/doctor/undo-N.sav`, `report-tmp.sav`, `bug-reports/exult-report-*` | game-doctor | Written only on user action. |

New save data goes into its own file named `<feature>.dat` (or `.txt`) in `<GAMEDAT>`, not into a stock file. Planned: `toolbar.dat` (tools-bar), `paperdoll.dat` (paperdolls). Any file added to `<GAMEDAT>` must load in stock Exult: stock Exult ignores unknown files in `gamedat`.

---

## 8. Branches checked

| Branch | Tip | State |
|---|---|---|
| `origin/master` | `656700524` | upstream, 24 Nov |
| `sir-local-preview` | `fc4b8d29b` | integration (read only here) |
| `sir-soundscape` | `bfe38130c` | preview plus 6 commits; kept for later |
| `feature/sound-map` | see card | new, from `origin/master` |
| `pr/*` (framework-list-widget, modern-ui, modern-ui-themed-gumps, shop-kit, key-bindings, troubleshooting, headless-autotest), `fix-*`, `sifixes-*`, `feature/shaded-light`, `feature/modern-dialogue`, `feature/container-list-view-v2`, `feature/game-doctor`, `sir-inventory-modern` | | ids confirmed per card |
| ui-consistency | no engine branch | design files only under `.agents/tasks/ui-consistency`; its ids are reserved above |
| `fix/magenta2`, `perf-fix`, `fix/perf-sfx-cache` | `6e0310933`, `fc4b8d29b`, `fc4b8d29b` | no commits of their own, no ids |

---

## 9. How to add a block

1. Pick the next free range from the planned table in section 1 (or the first free number in section 3).
2. Add the feature to the machine-readable block below and to the tables above, in a commit before any code uses the numbers.
3. Run `tools/sir/check-feature.sh <branch>`; item 3 must pass.

Machine-readable block (`tools/sir/check-feature.sh` reads it; one row per feature, `name | branches | exultmsg ranges | depends on`; a branch may use its own block and the blocks of the features it depends on):

```sir-registry
# name | branches (comma separated) | exultmsg id ranges (comma separated) | depends on (feature names)
dynamic-list-widget | pr/framework-list-widget,feature/dynamic-list-widget,feature/list-widget-sir | 0x6D0-0x6DF |
container-list-view | feature/container-list-view-v2 | 0xD94 | dynamic-list-widget
shop-kit | pr/shop-kit,feature/shop-kit-sir | | dynamic-list-widget
themed-gumps | pr/modern-ui-themed-gumps,feature/themed-gumps-sir | | dynamic-list-widget,modern-ui
modern-ui | pr/modern-ui,feature/modern-ui,feature/themed-widgets,feature/modern-ui-sir,fix/textinput-clean | 0xC00-0xD3F,0xDC0-0xDC5 |
modern-dialogue | feature/modern-dialogue | 0xDC6-0xDCF,0xDF9-0xDFE | modern-ui
key-bindings | pr/key-bindings,feature/key-bindings-sir | 0xDD0-0xDF8 | modern-ui
game-doctor | pr/troubleshooting,feature/game-doctor,feature/game-doctor-sir | 0xD40-0xD93 | modern-ui
shaded-light | feature/shaded-light,feature/shaded-light-grid,share/shaded-light,feature/shaded-light-clean,feature/wiring-shaded-light | 0x859,0xD95-0xDBF,0xDFF-0xE22 |
sound-map | feature/sound-map,feature/wiring-sound-map | 0xE23-0xE26 |
soundscape | sir-soundscape,feature/soundscape | 0xEA0-0xEAF | sound-map,modern-ui
quest-journal | quest-journal,feature/quest-engine,feature/quest-journal-window | 0x85A,0xE27-0xE3F,0xE4B-0xE4F,0xE90-0xE9F,0xEB0-0xEBF | modern-ui
party-inventory | sir-inventory-modern,feature/party-inventory | 0xE40-0xE4A,0xE50-0xE8F | modern-ui,dynamic-list-widget,container-list-view
shortcut-bar | feature/shortcut-bar,feature/shortcut-bar-v2,feature/tools-bar | 0xEC0-0xEFF | modern-ui
paperdolls | feature/paperdolls | 0xF00-0xF3F | modern-ui
readable-books | feature/readable-books | 0xF40-0xF7F | modern-ui
presets | feature/presets | 0xF80-0xFBF | modern-ui
controller | feature/controller | 0xFC0-0xFFF | modern-ui
tts | feature/tts | 0x1000-0x103F | readable-books
ui-consistency | feature/ui-consistency | 0x1040-0x10BF | modern-ui
sound-categories | feature/sound-categories | 0x10E0-0x10FF | sound-map
runtime-ttf | feature/runtime-ttf | 0x10C0-0x10DF | modern-ui
weather-cheat | feature/weather-cheat | 0x1100-0x111F | shaded-light
weather-drops | feature/weather-drops | 0x1120-0x113F | weather-cheat
cheat-npc-names | fix/cheat-npc-names | 0x1200-0x120F | modern-ui
options-reorg | feature/options-reorg | 0x1270-0x12BF | modern-ui,shaded-light,weather-drops,smooth-movement
smooth-movement | feature/smooth-movement | 0x1250-0x125F,0x1260-0x126F | controller,shaded-light
valuables-purse | feature/valuables-purse | 0x1160-0x116F | party-inventory
live-windows | feature/live-windows | 0x11C0-0x11CF | modern-ui,party-inventory,quest-journal
world-map | feature/world-map | 0x11D0-0x11EF | modern-ui,quest-journal
void-fill | feature/void-fill | 0x11F0-0x11FF |
environment-foundation | feature/environment-foundation | | shaded-light
audio-mix | feature/audio-mix | 0x12F0-0x12FF | sound-map,sound-categories,options-reorg
gpu-scaling | feature/gpu-scaling | 0x1240-0x124F |
sun-tint | feature/sun-tint | 0x1210-0x121F | shaded-light,options-reorg
relit-session-a | feature/relit-session-a | 0x1300-0x132F | shaded-light,environment-foundation,options-reorg,sun-tint
cheat-resurrect | feature/cheat-resurrect | 0x1390-0x139F |
worldmap-hires | feature/worldmap-hires | 0x13B0-0x13BF | world-map,modern-ui
relit-port | feature/relit-port | 0x13C0-0x13CF | gpu-scaler-device,relit-harness
clip-pack | feature/clip-pack-r2 | 0x13D0-0x13DF | 
journal-no-data | fix/journal-no-data | 0x13E0-0x13EF | quest-journal
relit-weather | feature/relit-weather | 0x13F0-0x13FF | relit-port
studio-undo | feature/studio-undo | 0x1410-0x141F | studio
```
---
## 10. tts block (29 Nov 2026, Text stream)
Read-aloud, conversations first. Branch `feature/tts`, cut from `feature/modern-ui-sir`. The conversation half depends on `modern-ui` (it hooks `Mui_dialogue`); the book half follows `readable-books`.
| Kind | Allocation | Notes |
|---|---|---|
| exultmsg ids | 0x1000-0x103F | Reserved in section 1. |
| Key actions | `TTS_STOP` 0x1000, `TTS_REPEAT` 0x1001 | Ids of their description strings, taken from the block above. |
| Config prefix | `config/audio/tts/*` | Keys: `enabled`, `backend`, `command`, `voice`, `rate`, `volume`, `speak_choices`, `speaker_names`, `avatar_voice`; batch 14 adds `pacing`, `pause_sentence`, `pause_clause`. Default `enabled` is `off`. Each key goes in `data/mui_config_keys.txt`. |
| Usecode intrinsics | none | |
| Save files | none | |
| `flx.in` entry (batch 14) | `data/flx.in`: `tts_pronounce.txt`, appended after `controller_map.txt` | Resource `EXULT_FLX_TTS_PRONOUNCE_TXT` (index 42 in batch 14). The Edition's pronunciation lexicon; `<PATCH>/tts_pronounce.txt` replaces its entries. |
| Patch-folder data files | `tts_names.txt`, `tts_pronounce.txt` (both optional) | Missing file means default behaviour. |
| tts-barks addendum (13 Dec 2026) | exultmsg 0x100B-0x100C; config `config/audio/tts/barks`; manifest `audio/speak_barks`; unit test `bark_filter_test`; scenario `tests/sir/tts_barks_test.sh` with usecode `ttsBarksHere` 0x2000, `ttsBarksConversation` 0x2001 and its steps 0x2002-0x2009 | Feature `feature/tts-barks` (change request to tts, edition T). 0x100B "Speak barks" (Options row), 0x100C its help. Scenario function numbers 0x2000-0x2009: every number 0x1F00-0x1FFF is already used by a test or mod function (checked 13 Dec), so the next free range is taken. No new intrinsic, key action, save file or `flx.in` entry. |
| tts-voices addendum (TTS 1.1, rebased 14 Dec 2026) | exultmsg 0x100D-0x1012 (voice for each character, speaking pace, creatures speak: label and help); config `voice_per_character`, `creatures`, `ssml` under `config/audio/tts/`; Options rows `voice_per_character`, `tts_pace`, `tts_creatures`; patch-folder data files `voice_cast.tsv` (shared cast file) and `tts_names.txt`, both optional | Feature `feature/tts-voices-r2`, edition T. Moved up from 0x100B-0x1010 because tts-barks took 0x100B-0x100C. No new intrinsic, key action, save file or `flx.in` entry. |

---
## 11. controller block (30 Nov 2026, Systems stream)
Gamepad support, part 1 (world play and map). Branch `feature/controller`, cut from `feature/key-bindings-sir`. Part 2 (window navigation) follows UI round 2 R11.
| Kind | Allocation | Notes |
|---|---|---|
| exultmsg ids | 0xFC0-0xFFF | Reserved in section 1. Key action texts, radial labels, glyph names (Xbox names by default), hints. |
| Key actions | `PAD_CURSOR_SNAP`, `PAD_RADIAL`, `PAD_TAB_NEXT`, `PAD_TAB_PREV` | Ids of their description strings, taken from 0xFC0-0xFFF. |
| Config prefix | `config/input/controller/*` | Keys: `enabled`, `deadzone`, `cursor_speed`, `glyphs`, `map`. Each key goes in `data/mui_config_keys.txt`. |
| Usecode intrinsics | none | |
| Save files | none | |
| `flx.in` entries | none | |
| Patch-folder data files | `controller_map.txt` (optional) | Missing file means the bundled map. |
---
## 12. weather-drops block (30 Nov 2026, Systems stream)
Larger, better rain and snow. Branch `feature/weather-drops`, cut from `sir-integration` with `feature/weather-cheat` merged (it uses the cheat window's weather buttons to take its comparison shots). It follows `shaded-light` (the drops keep being lit through `Shaded_light::begin_particles`).
| Kind | Allocation | Notes |
|---|---|---|
| exultmsg ids | 0x1120-0x113F | 32 ids, taken from the unassigned range after `weather-cheat` (0x1100-0x111F). 0x1120-0x112C used: size, density, fall speed, wind, splashes rows with help, and Classic, Larger, Large. |
| Key actions | none | |
| Config prefix | `config/video/weather_drops/*` | Keys: `size` (classic, larger, large), `density`, `speed`, `wind`, `splashes`. Defaults leave the game's own drops. Each key is in `data/mui_config_keys.txt`. |
| Usecode intrinsics | none | |
| Save files | none | |
| `flx.in` entries | none | |
| Patch-folder data files | none | |
---
## 13. tools-bar and quick-slots block (30 Nov 2026, Screens stream)
One strip, one branch: `feature/tools-bar`, cut from `sir-batch3`. The two cards share it. The machine-readable row `tools-bar | feature/tools-bar | 0xEC0-0xEFF` in section 9 covers both halves; the block is split here.
| Kind | Allocation | Notes |
|---|---|---|
| exultmsg ids | tools-bar 0xEC0-0xEDF, quick-slots 0xEE0-0xEFF | 32 ids each, from the 0xEC0-0xEFF block reserved in section 1. Labels, tooltips, readout formats, headings, "Assign to slot", the Options rows; slot tooltips, "no spellbook", "none left". |
| Key actions | `QUICK_SLOT` 0xEE0 | The id of its description string. The slot number is the key line's parameter 0-7 (as `move_selected` takes parameters in `defaultkeys.txt`). `TOOLS_USE_1..9` and `QUICK_HEAL` from the tools-bar card are released (dropped by the provisional answers P5 and Q1). |
| Config prefix | `config/video/toolbar/*` | Keys: `enabled` (default `no`), `opacity` (60-100, default 100). Each key goes in `data/mui_config_keys.txt`. The card's `dock`, `orientation`, `autohide`, `readouts` and `potions` keys are dropped (P4, P5). |
| Usecode intrinsics | none | The planned claim in section 3 is released. |
| Save files | `<GAMEDAT>/toolbar.dat` | Holds the quick-slot assignments (the drag-reorder it was reserved for is dropped). Written only when the bar is enabled and a slot was assigned. Stock Exult ignores it. |
| `flx.in` entries | `toolbar_items.txt` | Appended after `item_categories.txt` in `data/bg/flx.in` and `data/si/flx.in`. |
| Patch-folder data files | `toolbar_items.txt` | Missing means the bundled table. |
Contract for `feature/controller-windows` (read-only use; signatures fixed on `feature/tools-bar`):
- `Mui_tools_bar* Mui_tools_bar::get()`, `const std::vector<Tools_slot>& slots() const`, `bool use_slot(int index)`, `bool use_quick(int slot)`.
- `Quick_slots::view(Actor*)` returns per slot `{ref, count, usable, reason}`; `Quick_slots::use(Actor*, int slot)` uses the slot for that character. `quick_slot_count` is 8.
---
## 14. valuables-purse block (1 Dec 2026, Integration)
Branch `feature/valuables-purse`. The purse row in the inventory tree reads `Purse (36)` with exultmsg 0x1160 (`%s (%d)`). It first used 0x1120, which clashed with weather-drops; moved at batch 4 integration.

| Kind | Allocation | Notes |
|---|---|---|
| exultmsg ids | 0x1160-0x116F | 16 ids; 0x1160 used. |
| Key actions, config keys, usecode intrinsics, save files, `flx.in` entries | none | |
Signatures as built on `feature/tools-bar` (replace the two lines above): `Quick_slots::view(int npc, Quick_world&)` and `Quick_slots::use(int npc, int slot, Quick_world&)` take the NPC number; the bar's own `std::vector<Slot_view> quick_view()`, `int selected_npc() const`, `void next_member()`, `focus_move(int)` and `activate_focus()` work on the selected character. Exultmsg ids used: 0xEC0-0xEC7, 0xEE0-0xEE5.

## 15. shortcut-bar block (30 Nov 2026, Screens stream)
James rejected the Tools bar on 30 Nov; `feature/tools-bar` is not integrated. Its block 0xEC0-0xEFF is renamed `shortcut-bar` and reused by `feature/shortcut-bar` (cut from `sir-integration` 57d07865e), the customisable Exult shortcut bar. Section 13 stays as the record of the Tools bar's use; its `config/video/toolbar/*` keys, `toolbar.dat` and `toolbar_items.txt` are released.
| Kind | Allocation | Notes |
|---|---|---|
| exultmsg ids | 0xEC0-0xEF4 | 0xEC0-0xEC4 Options section and groups; 0xEC8-0xED0 the bar rows; 0xED1-0xEDF one label per icon slot; 0xEE0-0xEE1 key action texts; 0xEE2-0xEE4 zone help; 0xEE5-0xEF3 icon names; 0xEF4 "(none)". 0xEC5-0xEC7 and 0xEF5-0xEFF free. |
| Key actions | `QUICK_SLOT` 0xEE0, `SHORTCUT_BAR_FOCUS` 0xEE1 | Unbound by default. While the quick slots show, the stock "inventory N" digits 1-8 yield to them; a player or mod binding wins. |
| Config prefix | `config/shortcutbar/<game>/*` | `<game>` is `bg` or `si`. Keys: `custom` (no), `quick` (no), `place` (own, dock, reset), `menu_1..3`, `game_1..6`, `play_1..6`, `pos_<w>x<h>`. A sub-prefix of the stock `config/shortcutbar/` section. |
| Save files | `<GAMEDAT>/shortcutbar.dat` | Quick-slot assignments; written only when customisation is on and a slot is set. One more empty flex entry in a save, as questlog.txt. |
| `flx.in` entries | `shortcut_items.txt` | Appended after `item_categories.txt` in `data/bg/flx.in` and `data/si/flx.in`. |
| Patch-folder data files | `shortcut_items.txt` | Missing means the bundled table. |
| Usecode intrinsics | none | |

---
## 16. shortcut-bar-v2 allocations (2 Dec 2026, Screens stream)
Branch `feature/shortcut-bar-v2` (floating, movable, dockable bar) works inside the existing `shortcut-bar` block 0xEC0-0xEFF and takes its last eleven free ids; no new block. The machine-readable row of section 9 lists the branch under `shortcut-bar`.
| Kind | Allocation | Notes |
|---|---|---|
| exultmsg ids | 0xEF5-0xEFF | 0xEF5 `SHORTCUT_BAR_MOVE` key action text; 0xEF6 "Bar movement" row; 0xEF7 "Dock edge" row; 0xEF8 "Snap to edges" row; 0xEF9 "Fixed"; 0xEFA "Floating"; 0xEFB "Top"; 0xEFC "Bottom"; 0xEFD "Left"; 0xEFE "Right"; 0xEFF help line for the new rows. The block is then full; more ids need a new block from 0x11B0. |
| Key actions | `SHORTCUT_BAR_MOVE` 0xEF5 | Unbound by default. Starts keyboard or pad move mode on the bar. |
| Config keys | `config/shortcutbar/<game>/mode`, `edge`, `snap` | `mode` fixed (default) or floating; `edge` top (default), bottom, left, right; `snap` yes (default). Existing `place` and `pos_<w>x<h>` keep their meaning. |
| Save files, `flx.in` entries, patch-folder data files, usecode intrinsics | none | |
---
## 17. live-windows block (2 Dec 2026, Screens stream)
Branch `feature/live-windows` (cut from `sir-integration` 412cb4144): with the stock option `config/gameplay/gumps_dont_pause_game` on, the themed Quest Journal opens as a non-modal window over the running game, as the Inventory and the classic gumps already do. No new config key: the themed Options row of that key is relabelled.
| Kind | Allocation | Notes |
|---|---|---|
| exultmsg ids | 0x11C0-0x11CF | 0x11C0 "Pause while windows are open" (themed Options label of `gumps_dont_pause_game`, same sense as the stock "Gumps pause game"); 0x11C1 its help line. 0x11C2-0x11CF free. Classic Options keep 0x62B and 0xC56. |
| Key actions, config keys, usecode intrinsics, save files, `flx.in` entries, patch-folder data files | none | |
---
## 18. world-map block (2 Dec 2026, Screens stream)
Branch `feature/world-map`, cut from `sir-integration` 412cb4144 (transitional exception: it needs the quest engine, the themed window shell and the floating shortcut bar, which exist only there). Card: `.agents/tasks/pm/cards/world-map.md`.
| Kind | Allocation | Notes |
|---|---|---|
| exultmsg ids | 0x11D0-0x11EF | 32 ids. 0x11D0 `WORLD_MAP` key action text; 0x11D1 `WORLD_MAP_PIN` key action text; 0x11D2-0x11DF window, legend, hints and messages; 0x11E0-0x11EB Options group, rows, help lines; 0x11EC-0x11EF free. |
| Key actions | `WORLD_MAP` 0x11D0, `WORLD_MAP_PIN` 0x11D1 | Unbound by default. `WORLD_MAP` opens (and closes) the map; `WORLD_MAP_PIN` drops a pin at the Avatar. |
| Usecode intrinsics | BG and SI Beta 0xF6-0xF8, SI 0xF7-0xF9 | `world_map_reveal_area(map, x0, y0, x1, y1)`, `world_map_reveal_place(name)`, `world_map_reveal_quests()`. Provisional, as the doctor intrinsics. They return 0 and change nothing while the option is off. |
| Config keys | `config/video/worldmap/enabled` (no), `config/video/worldmap/quest_markers` (yes) | Each in `data/mui_config_keys.txt`. |
| Save files | `<GAMEDAT>/worldmap.dat` | Explored cells per map, visited places, pins. Written only with the option on and something to save. |
| Patch-folder data files | `quest_places.txt` | Format at the top of the file (mod branch `content/quest-data`). Missing means no markers or named places. |
| exultmsg ids (batch 9) | 0x11E6-0x11EF | The ten free ids of the block are enough for the art, icon and legend work (batch 9); no extra block 0x11F0-0x11FF is taken, so section 1 is unchanged. |
| `gumps.vga` shape | 256 (`gumps/worldmap_icons`), frames 0-9 | Optional patch override of the built-in map glyphs; frame N is icon kind N (town, dungeon, shrine, POI, quest giver, quest target, quest step/area, pin, Avatar, spare). The number lies above every stock BG and SI shape (highest stock is 91 in SI), so with no patch shape nothing is found and the built-in glyph is drawn. The code uses the number directly, so `bggame.cc`/`sigame.cc` get no `add_shape` line. |
| `quest_places.txt` region row field | optional trailing `kind` | One of `place`, `town`, `dungeon`, `shrine`, `poi`. Absent or unknown means `place`. |
| exultmsg ids (batch 10) | 0x11EC-0x11ED | 0x11EC "Below ground. The map shows the entrance you used." (side column note); 0x11ED "Below ground: shown at its entrance" (hover panel line). 0x11EE-0x11EF stay free. |
| `flx.in` entry (batch 10) | `data/si/flx.in`: `worldmap_si.txt`, appended after `shortcut_items.txt` (tools-bar) | Resource `files/worldmap` (`EXULT_SI_FLX_WORLDMAP_SI_TXT`). The overworld's calibration, margin blocks and entrances for the illustrated map. Black Gate has none. |
| Patch-folder data files (batch 10) | `worldmap_si.txt`, `worldmap_si.png` | `worldmap_si.txt` replaces the bundled table whole. `worldmap_si.png`: a mod's or player's own map art in the stock layout (any size, 1608x1600 recommended). Missing: bundled table, the game's own `sprites/map` picture upscaled. |
| Save file line (batch 10) | `surface TX TY` in `<GAMEDAT>/worldmap.dat` | The last overworld tile, written only while known. Same file and rule as above. |
| `flx.in` entry (batch 14) | `data/si/flx.in`: `worldmap_poi_si.txt`, appended after `worldmap_si.txt` | Resource `files/worldmap_poi` (`EXULT_SI_FLX_WORLDMAP_POI_SI_TXT`). Rules (shape numbers only, no map data) for the points of interest found in the installed game's map. Black Gate has none. |
| Patch-folder data file (batch 14) | `worldmap_poi_si.txt` | Replaces the bundled rules whole. Missing: bundled rules. |
| Save file lines (batch 14) | `worldmap_pois 1 STAMP COUNT` and `poi KIND TX TY RADIUS COUNT NAME` at the end of `<GAMEDAT>/worldmap.dat`; visited POIs as `place poi:KIND:TX:TY` | The cache of the found POIs (written with the rest of the file, only while the map is on). |
| `quest_places.txt` rows (batch 14) | `poi hide \| X \| Y \| RADIUS`, `poi name \| X \| Y \| RADIUS \| NAME [\| KIND]`; region `kind` adds `gate`, `dock` | The mod hides or renames a found POI. |
| `gumps.vga` shape 256 frames (batch 14) | 10 Serpent Gate, 11 dock | Same optional override as frames 0-9. |
| exultmsg ids (batch 14) | none new | 0x11EB (the kind labels) gains two entries at its end, "Serpent Gate" and "Dock"; the filter rows reuse the kind labels. |
| `flx.in` entries | none | |
---
## 19. paperdolls redesign allocations (2 Dec 2026, Screens stream)
Branch `feature/paperdolls` (batch 9 commits on top of 4f4c0206c). Card: `.agents/tasks/pm/cards/paperdolls.md`. The exultmsg ids stay inside the block of section 1 (0xF00-0xF3F).
| Kind | Allocation | Notes |
|---|---|---|
| exultmsg ids | 0xF32-0xF38 | Stats panel: Vitals, Character, Health, Mana, Dexterity, Intelligence, Combat. 0xF39-0xF3F free. |
| Config keys | `config/gameplay/paperdoll/pos_<W>x<H>` | Inside the `config/gameplay/paperdoll/*` prefix of section 4; in `data/mui_config_keys.txt`. Written when a drag ends. |
| `gumps.vga` shapes | 257 frames 0-14 (empty-slot pictograms), 258 frame 0 (the plate) | Optional patch override of the code-drawn pictures, named by the `paperdoll_glyph` section of `gump_info.txt`. Above every stock BG and SI shape, beside the world map's 256. No `add_shape` line. 259 is not taken. |
| `gump_info.txt` sections | `paperdoll_glyph`; set 5 of `paperdoll_slot`; fields 4-6 of `paperdoll_stats` | Names checked against upstream's `gump_info.txt` (none collide). |
| `flx.in` entries | none | |
---
## 20. void-fill block (3 Dec 2026, Systems stream)
Branch `feature/void-fill`, cut from `sir-integration` 6fde3af1e. Card: `.agents/tasks/pm/cards/void-fill.md`. A renderer-side snow or rock texture over the unfinished black mountain rock of Serpent Isle's overworld, from a mask file.
| Kind | Allocation | Notes |
|---|---|---|
| exultmsg ids | 0x11F0-0x11FF | 16 ids. 0x11F0 Options row "Fill empty mountains"; 0x11F1 its help line. 0x11F2-0x11FF free. |
| Config keys | `config/video/void_fill` | yes or no, default no. In `data/mui_config_keys.txt`. |
| Patch-folder data files | `void_fill.txt`, `void_fill.msk` | Read only when the option is on. Either missing means nothing is painted. |
| Key actions, usecode intrinsics, save files, `flx.in` entries | none | |
---
## 21. smooth-movement block (7 Dec 2026, Systems stream)
Branch `feature/smooth-movement`, cut from `sir-integration` a9e5f2c82 (transitional exception: needs controller and shaded light). Cards: `.agents/tasks/pm/cards/smooth-movement.md`, `smooth-zoom.md`. Smooth walking (adapted from XCAST3D's standalone/smooth-walking) and smooth camera zoom.
| Kind | Allocation | Notes |
|---|---|---|
| exultmsg ids | 0x1250-0x125F | 0x1250 "Smooth walking:", 0x1251 its help. 0x1252-0x125F free. |
| exultmsg ids | 0x1260-0x126F | 0x1260 "Smooth zoom", 0x1261 its help. 0x1262-0x126F free. |
| Config keys | `config/gameplay/smooth_walking`, `config/video/smooth_zoom` | yes or no, default no. In `data/mui_config_keys.txt`. |
| Patch-folder data files | `zoom_regions.txt` | Read only when the zoom option is on; missing means no zoom. |
| Environment | `EXULT_GLIDE_LOG` | Smooth walking's diagnostic log (was `QOTC_GLIDE_LOG` in his branch). |
| Key actions, usecode intrinsics, save files, `flx.in` entries | none | |
---
## 22. environment-foundation block (9 Dec 2026, Systems stream)
Branch `feature/environment-foundation`, cut from `sir-integration` babed73e8. Card: `.agents/tasks/pm/cards/environment-foundation.md`. The roof map, region table, window list, material class table and weather state that the weather, particle, colour and cave cards read. It draws nothing.
| Kind | Allocation | Notes |
|---|---|---|
| exultmsg ids | none | No Options rows now: the options reorganisation introduces a settings manifest, and the three keys below go in it. |
| Config keys | `config/video/environment/enabled` (no), `fade_tiles` (data, 0-8), `dump_dir` (empty) | Each in `data/mui_config_keys.txt`. `dump_dir` is debug only. |
| Patch-folder data files | `environment.txt` | Format in `environment_core.h`. Read only when the option is on; missing means empty tables. |
| Key actions, usecode intrinsics, save files, `flx.in` entries | none | |

## 23. options-reorg block (9 Dec 2026, Screens stream)
Branch `feature/options-reorg`. Card: `.agents/tasks/pm/cards/options-reorg.md`. Doc: `docs/options_reorg.md`.
| Kind | Allocation | Notes |
|---|---|---|
| exultmsg ids | 0x1270-0x12BF | 0x1270-0x1274 section labels, 0x1275-0x127D group labels, 0x127E-0x1283 "Follow the menu style" and the preset names, 0x1284-0x1288 preset rows and the suggestion line, 0x1289-0x1293 per-window style rows, 0x1294-0x1297 cheat groups. 0x1298-0x12BF free. |
| Config keys | `config/video/perf_preset`, `config/video/perf_suggest`, `config/video/perf_preset_machine`, `config/gameplay/window_style/*` | In `data/mui_config_keys.txt`. `perf_preset` is only written when a preset is chosen. `dialogue_style` (older) is the Conversations window's own key. |
| Patch-folder data files, key actions, usecode intrinsics, save files, `flx.in` entries | none | |
## 24. audio-mix block (9 Dec 2026, Systems stream)
Branch `feature/audio-mix`, cut from `sir-integration` 84a5ed8c3 (transitional exception: it needs the settings manifest of options-reorg and the sound categories). Cards: `.agents/tasks/pm/cards/music-crossfade.md` (phase 1, with stings) and `positional-sound.md` (phase 2), merged by the re-phasing plan. Doc: `docs/audio_mix.md`.
| Kind | Allocation | Notes |
|---|---|---|
| exultmsg ids | 0x12F0-0x12FF | 0x12F0-0x12F3 used (two Options rows and their help). 0x12F4-0x12FF free. The first draft of this block took 0x12C0-0x12CF, which codex already uses. |
| Config keys | `config/audio/crossfade/enabled` (no), `config/audio/positional/enabled` (no) | Each in `data/mui_config_keys.txt`. Two manifest rows: `audio/crossfade` in `sound/music`, `audio/positional` in `sound/effects`. |
| Patch-folder data files | `music_states.txt`, `positional_sound.txt` | Formats in `audio/audiomix_core.h` and `docs/audio_mix.md`. Each is read only when its option is on. |
| Key actions, usecode intrinsics, save files, `flx.in` entries | none | Stings read the quest journal's and the world map's own events; no usecode call is added. |
## 25. sun-tint block (9 Dec 2026, Systems stream)
Branch `feature/sun-tint`, cut from `sir-integration` 84a5ed8c3 (batch 19; transitional exception: needs shaded light and the options-reorg manifest). Card: `.agents/tasks/pm/cards/sun-tint.md`. Doc: `docs/sun_tint.md`.
| Kind | Allocation | Notes |
|---|---|---|
| exultmsg ids | 0x1210-0x121F | 0x1210 "Sun tint", 0x1211 its help, 0x1212 "Tint strength", 0x1213 its help, 0x1214 "Fade light changes", 0x1215 its help. 0x1216-0x121F free. |
| Config keys | `config/video/sun_tint/{enabled,strength,fade}` | `enabled` no, `strength` 60, `fade` yes. In `data/mui_config_keys.txt`. |
| Patch-folder data files | `sun_tint.txt` | Replaces the bundled ramp (`data/sun_tint.txt` in `exult.flx`); read only when the option is on. |
| `flx.in` entries | `exult.flx` `sun_tint.txt` | Index 43. |
| Key actions, usecode intrinsics, save files | none | The tint is a function of the clock. |
## 26. relit-session-a block (9 Dec 2026, Graphics stream)
Branch `feature/relit-session-a`, cut from `sir-integration` f7ffd5370 (batch 20; transitional exception: needs shaded light, the environment foundation, the options-reorg manifest and sun tint). Cards: `.agents/tasks/pm/cards/relit-{roof-map,lut-looks,moons}.md`. Docs: `docs/roof_map.md`, `docs/lut_looks.md`, `docs/moons.md`.
| Kind | Allocation | Notes |
|---|---|---|
| exultmsg ids | 0x1300-0x132F | 0x1300-0x130F roof map, 0x1310-0x131F LUT looks (label, help, strength label, strength help, then 12 look names: none and 11), 0x1320-0x132F moons. |
| Config keys | `config/video/roof_map/weather` (no), `config/video/lut/{file,strength}` (none, 100), `config/video/moons/{enabled,shadows}` (no, yes) | Each in `data/mui_config_keys.txt`. |
| Patch-folder data files | `luts/*.cube`, `moons.txt` | `.cube` files are read only when a look is chosen; `moons.txt` only when moons are on (Black Gate). |
| `flx.in` entries | `exult.flx`: 11 LUT tables after `sun_tint.txt` (index 43, so 44-54); `data/bg/flx.in`: `moons.txt` after `shortcut_items.txt` | |
| Key actions, usecode intrinsics, save files | none | |
## 27. seasons block (Graphics stream)
Branch `feature/seasons`, cut from `feature/relit-session-a` 49c286748 (declared dependency: LUT looks). Card: `.agents/tasks/pm/cards/relit-climate.md` (section "Moved up and approved"). Doc: `docs/seasons.md`.
| Kind | Allocation | Notes |
|---|---|---|
| exultmsg ids | 0x1330-0x133F | 0x1330 "Seasons", 0x1331 its help, 0x1332 "Season colours", 0x1333 its help. 0x1334-0x133F free. |
| Config keys | `config/video/seasons/{enabled,strength}` | `enabled` no, `strength` 100. In `data/mui_config_keys.txt`. Manifest rows `display/seasons` (no, no, yes, yes) and `display/season_strength`. |
| Patch-folder data files | `seasons.txt`, `luts/season_*.cube` | `seasons.txt` is read only while the option is on; bundled for Serpent Isle. |
| `flx.in` entries | `exult.flx`: `season_spring/summer/autumn/winter.cube` after `ega.cube` (55-58); `data/si/flx.in`: `seasons.txt` last | |
| Environment | `EXULT_SEASONS` (1 or 0) | Test hook. |
| Key actions, usecode intrinsics, save files | none | Everything is worked out from the clock and the Avatar's tile. |
---
## 28. gpu-scaling block (12 Dec 2026, Systems stream)
Branch `feature/gpu-scaling`, cut from `fix/upstream-sync-2026-12-12` 56970e0ff (upstream #1066 is in that base). Doc: `docs/gpu_scaling.md`.
| Kind | Allocation | Notes |
|---|---|---|
| exultmsg ids | 0x1240-0x124F | 0x1240 "GPU scaling", 0x1241 its help, 0x1242 "Automatic", 0x1243 "Off". 0x1244-0x124F free. |
| Config keys | `config/video/scaler_gpu`, `config/video/scalefx_gpu` | Upstream names, `auto` default. Both in `data/mui_config_keys.txt` (`config/video/vsync` was already there). |
| Key actions, usecode intrinsics, save files, `flx.in` entries, patch-folder data files | none | |

---
## 32. cheat-resurrect block (13 Dec 2026, Screens stream)
Branch `feature/cheat-resurrect`, cut from `sir-integration` 012cb9988 (batch 21). Card: `.agents/tasks/pm/cards/cheat-resurrect.md`. Doc: `docs/cheat_resurrect.md`.
| Kind | Allocation | Notes |
|---|---|---|
| exultmsg ids | 0x1390-0x139F | 0x1390 "Resurrect", 0x1391 its help, 0x1392 "%s is alive again", 0x1393 "Not dead", 0x1394 "No body found", 0x1395 key action text "Resurrect target", 0x1396 "That is not an NPC's body", 0x1397 "Resurrect at home", 0x1398 "Cheats are off", 0x1399 "Not an NPC". 0x139A-0x139F free. |
| Key actions | `RESURRECT_TARGET` (message 0x1395) | cheat keys; default `Alt-R` in `data/si/defaultkeys.txt` and `data/bg/defaultkeys.txt`. |
| Config keys, patch-folder data files, `flx.in` entries, usecode intrinsics, save files | none | |
---
## 31. hires-overlays block (13 Dec 2026, Screens stream)
Branch `feature/hires-overlays`, cut from `sir-integration` 012cb9988 (batch 21; transitional exception: needs shortcut bar v2, the Edition's UI layers and runtime TTF). Card: `.agents/tasks/pm/cards/hires-overlays.md`. Doc: `docs/hires_overlays.md`. Edition T.
| Kind | Allocation | Notes |
|---|---|---|
| exultmsg ids | 0x1380-0x138F | 0x1380 "Hi-res overlays", 0x1381 its help. 0x1382-0x138F free. |
| Config keys | `config/video/hires_overlays/enabled` | `no` by default. In `data/mui_config_keys.txt`. Manifest row `display/hires_overlays`. |
| Patch-folder data files | `hires_overlays.flx` | Replaces the bundled set; read only while the option is on in Enhanced or Modern. Record 0 is the palette, record 1 the manifest. |
| `flx.in` entries | none | The bundled sets are their own files, `<DATA>/hires_overlays_bg.flx` and `hires_overlays_si.flx` (manifests alongside as `.txt`), not indices in `exult.flx`. |
| Environment | `EXULT_HIRES_OVERLAYS` (1 or 0) | Test hook. |
| Key actions, usecode intrinsics, save files | none | |
| voice-pack block (14 Dec 2026, rebased) | exultmsg 0x13D0-0x13DF (0x13D0 "Voice clips", 0x13D1 its help, 0x13D2 "Voice clips for barks", 0x13D3 its help; 0x13D4-0x13DF free); config `config/audio/voice/{enabled,path,barks}` (not under `config/audio/tts/`, so a pack plays with Read aloud off); patch-folder pack `<PATCH>/voice/<game>/index.tsv` and `clips/` (never bundled or committed); env `EXULT_VOICE_LOG`; test usecode 0x2100-0x2109 (`tests/sir/clip_pack.uc`); manifest rows `audio/voice_clips`, `audio/voice_clip_barks` | Feature `feature/clip-pack-r2`, edition T, depends on `feature/tts-voices-r2`. Moved from 0x13A0-0x13AF because batch 25 gave 0x13A0-0x13A3 to ui-font-size and 0x13B0-0x13BF to worldmap-hires. No key action, intrinsic, save file or `flx.in` entry. |
---
## 33. worldmap-hires block (16 Dec 2026, Screens stream)
Branch `feature/worldmap-hires`, cut from `sir-integration` 63e360709 (batch 24). Card: `.agents/tasks/pm/cards/worldmap-hires.md`. Doc: `docs/worldmap_hires.md`. Edition T.
| Kind | Allocation | Notes |
|---|---|---|
| exultmsg ids | 0x13B0-0x13BF | 0x13B0 Options row "Detailed world map:", 0x13B1 its help, 0x13B2 progress line "Drawing the detailed map: %1%", 0x13B3 "Landmark" (the legend word for a point of interest on the detailed map). 0x13B4-0x13BF free. |
| Config keys | `config/video/worldmap/detail` | `yes` by default, in Modern only (Classic and Enhanced never read it). In `data/mui_config_keys.txt`. |
| Environment | `EXULT_WORLDMAP_CACHE` (folder), `EXULT_WORLDMAP_THREADS` (1-16) | Test hooks: where the cache is kept, and how many threads draw it. |
| Cache files | `<HOME>/worldmap_cache/si-<stamp>.wmc` | Made at run time from the player's own game files and the patch; never shipped. Caches of other game files are removed after 30 days. |
| Patch-folder data files, `flx.in` entries, usecode intrinsics, key actions, save files | none | `worldmap_poi_si.txt` (existing) is edited: the shrine rule becomes a landmark rule and the obelisk rule goes. |
---
## 34. relit-port block (14 Dec 2026, Graphics stream, edition T)
Branch `feature/relit-port`, cut from `fix/upstream-sync-2026-12-12` 56970e0ff (declared dependencies: the SDL_GPU scaler device in `imagewin/imagewin.cc`, and the harness `feature/relit-harness`, brought in by path). Card: `.agents/tasks/pm/cards/relit-port.md`. Doc: `docs/relit_port.md`. Section 28 is the relit-tier block, which is not in this base.
| Kind | Allocation | Notes |
|---|---|---|
| exultmsg ids | 0x13C0-0x13CF | Relit mode option row, help, and fallback messages. 0x1340-0x134F is relit-tier's block. |
| Config keys | `config/video/relit/mode`, `config/video/hd_lut`, `config/video/hd_lut_strength` | `mode` is `off` or `on`, default `off` (off: identical to stock). `hd_lut` names a `.cube` look, default none. `hd_lut_strength` 0-100. Each goes in `data/mui_config_keys.txt` in the wiring commit. |
| Patch-folder data files | `hd_lights.txt` | Light rows plus per-game rows (`calendar`, `sky`, `palettes`, `shore`, `material`). Read only when Relit mode is on; with no file or row the reference values apply. Bundled `data/hd_lights.txt` holds `[bg]`. |
| Config keys (Relit reference, read as theirs, all default as in the reference) | `config/video/hd_lighting` (old name of `relit/mode`), `hd_bloom`, `hd_tilt_shift`, `hd_vignette`, `hd_stereo`, `hd_ambient_occlusion`, `hd_terrain`, `hd_crt`, `hd_water`, `hd_weather`, `hd_seasons`, `hd_clouds`, `hd_quality`, `hd_effects/*` | Added to the `config/video/hd_*` prefix of this block. Each has a row in `data/mui_config_keys.txt` (wiring commit). |
| Environment | `EXULT_DEV_SCRIPT`, `EXULT_SHIM_STEP_MS` | Test hooks, compiled only with `RELIT_CAPTURE_SHIM`. `EXULT_HIDDEN_WINDOW` is gpu-scaling's hook, read in every build; the shim uses it too. |
| Key actions, usecode intrinsics, save files | none | |
## 35. journal-no-data block (Screens stream, fix for the public engine beta 3)
Branch `fix/journal-no-data`, cut from `sir-integration` 55ba83710. Edition T. A bug fix: in Enhanced or Modern the journal and its Bestiary and Library sections open and say so when the game or mod has no `quests.txt` or `codex.txt`.
| Kind | Allocation | Notes |
|---|---|---|
| exultmsg ids | 0x13E0-0x13EF | 0x13E0 "This game or mod has no quest data yet.", 0x13E1 "No Bestiary data for this game yet.", 0x13E2 "No Library data for this game yet.". 0x13E3-0x13EF free. |
| Config keys, patch-folder data files, `flx.in` entries, usecode intrinsics, key actions, save files | none | |
---
## 36. relit-weather block (17 Dec 2026, Graphics stream, edition T)
Branch `feature/relit-weather`, cut from `feature/relit-port-r2` (declared dependency: the Relit port). Card: `.agents/tasks/pm/cards/relit-weather.md`. Doc: `docs/relit_weather.md`.
| Kind | Allocation | Notes |
|---|---|---|
| exultmsg ids | 0x13F0-0x13FF | 0x13F0-0x13F8 used by the "Ground now" cheat row (preview); 0x13F9-0x13FF free. |
| Config keys | none | The weather reads the existing `video/hd_weather` and `video/hd_seasons`. |
| Patch-folder data files | `hd_lights.txt` rows `weather_region` and `climate` | `weather_region x y r wet storm fog cold gloom dry mild` (one per region, `[bg]` and `[si]`), `climate history_hours=360`. Read only when Relit mode is on; with no rows the sky is the same everywhere. |
| Environment | none | Dev script commands (`wetness`, `snowcover`, `ice`, `gale`, `overcast`, `sea`, `date`, `climate`, `fx`; phase 4: `effect`, `hit`, `scorch`) are compiled only with `RELIT_CAPTURE_SHIM`. |
| Key actions, usecode intrinsics, save files, flx.in entries | none | |
---
## 37. map-split-selftest block (17 Dec 2026, Mod stream)
Branch `feature/map-split-selftest`, cut from `sir-integration` 63e360709. Card: `.agents/tasks/pm/cards/map-split-selftest.md`. Doc: `docs/sir/map-split-selftest.md`. Edition T.
| Kind | Allocation | Notes |
|---|---|---|
| Config keys | `config/debug/warn_empty_move`, `config/debug/warn_empty_move_shapes` | `no` and blank by default. In `data/mui_config_keys.txt`. |
| exultmsg ids, key actions, usecode intrinsics, flx.in entries, save files | none | |
---
## 39. relit-sync-032 block (27 Dec 2026, Graphics stream, edition T)
Branch `feature/relit-sync-032`, cut from `sir-integration` ba1879cfe (declared dependencies: `feature/relit-sync-022`, `fix/relit-memory-stall`, `feature/relit-si-rows`). Card: `.agents/tasks/pm/cards/relit-sync-032.md`. Doc: `docs/relit_sync_032.md`. Section 38 is `feature/charset-phase0`'s.
| Kind | Allocation | Notes |
|---|---|---|
| Config keys | `config/video/hd_crt_ui`, `config/video/hd_crt_flat` | `hd_crt_ui` `yes` by default, `hd_crt_flat` `no`; both read only with Relit on and `hd_crt` not `off`. In `data/mui_config_keys.txt`. |
| Patch-folder data files | `hd_lights.txt` row command `shut_frames <shape> <frames>` | New. `patch`, `snowcap` and `material <shape>:<frame> <kind>` already existed; `snowcap` now also gives the shape a stone base. Rows added in `[si]`: `daylight_frames`/`shut_frames` for 290 and 291, `material 63:16-19,28-31 void`, `patch 194 840 843 844`. |
| exultmsg ids | none | The card reserved four ids for two Options rows, but `hd_crt` has no Options row (the Relit keys are shown only in the Advanced tab of the config editor), so there is no label or help to put them in. |
| Patch-folder data files (relief, FEAT-003) | `hd_lights.txt` row command `relief <family> <value> <shapes> <frames>` | New. Families `ground`, `late`, `vehicle`, `fixture`, `building`, `decal`, `spectral`, `plank`, `floor`, `roof`, `sign`. 459 generated rows in `[bg]` and `[si]` between BEGIN and END lines, made by `tools/sir/relit-sync/gen_relief_rows.py` from `tools/sir/relit-sync/relief-dump-v032.txt`. No `roofcover` command: the roof covering is the `roof` family. |
| Key actions, usecode intrinsics, save files, `flx.in` entries | none | |
## 40. hires-conversation-portraits block (30 Dec 2026, Screens stream, edition T)
Branch `feature/hires-conversation-portraits`, cut from `feature/hires-overlays` d080a608b (its one declared dependency). Card: `.agents/tasks/pm/cards/hires-conversation-portraits.md`. Doc: `docs/hires_conversation_portraits.md`.
| Kind | Allocation | Notes |
|---|---|---|
| exultmsg ids | 0x1480-0x148F | 0x1480 "Hi-res conversation faces", 0x1481 its help. 0x1482-0x148F free. |
| Config keys | `config/video/hires_overlays/conversation_faces` | `no` by default. In `data/mui_config_keys.txt`. Manifest row `display/hires_conversation_faces`. |
| Patch-folder data files | `hires_overlays.flx` (existing) | New `faces` rows (scale 1-32) and sprite records with their own palette (bit 15 of the width). Read for faces only while the key is on. |
| `flx.in` entries | none | No faces are bundled. |
| Environment | `EXULT_HIRES_FACES` (1 or 0) | Test hook. |
| Key actions, usecode intrinsics, save files | none | |
## 41. text-effect-duration block (30 Dec 2026, Integration batch 30, edition T)
Branch `fix/floating-text-duration`. Card: `.agents/tasks/pm/cards/text-effect-duration.md`. Doc: `docs/text_effect_duration.md`. Wiring added at integration.
| Kind | Allocation | Notes |
|---|---|---|
| exultmsg ids | 0x1490-0x149F | 0x1490 "Floating text duration", 0x1491 its help. 0x1492-0x149F free. |
| Config keys | `config/gameplay/text_effect_duration` | 100 by default (stock). In `data/mui_config_keys.txt`. Options row `engine/text_effect_duration`. |
| Key actions, usecode intrinsics, save files, `flx.in` entries | none | |
## 42. full-body-portraits block (31 Dec 2026, Screens stream, edition T)
Branch `feature/full-body-conversation` (step 1), cut from `feature/hires-conversation-portraits` e08f9877d (its one declared dependency). Card: `.agents/tasks/pm/cards/full-body-portraits.md`. Doc: `docs/full_body_portraits.md` (after merge). Step 2 (`feature/full-body-bestiary`) uses the same block.
| Kind | Allocation | Notes |
|---|---|---|
| exultmsg ids | 0x14A0-0x14A7 | 0x14A0 "Full-body portraits in conversations", 0x14A1 its help, 0x14A2 "Full-body portraits in the Bestiary", 0x14A3 its help (step 2). 0x14A4-0x14A7 free. 0x14A8-0x14AF returned to the free range. |
| Config keys | `config/video/hires_overlays/full_body_conversation`, `.../full_body_codex` | `no` by default. In `data/mui_config_keys.txt`. Manifest rows `display/full_body_conversation`, `display/full_body_codex`. |
| Patch-folder data files | `hires_bodies.flx` (new file, existing container format) | `bodies` source rows `bodies <face shape> <frame> <scale> <record>`, scales 4 and 8 shipped (1-32 allowed). Read only while a full-body row is on. One optional `codex.txt` line pair, `portrait:` / `portrait_frame:` (step 2). |
| `flx.in` entries | none | No bodies are bundled. |
| Environment | `EXULT_HIRES_BODIES` (1 or 0) | Test hook. |
| Key actions, usecode intrinsics, save files | none | |
