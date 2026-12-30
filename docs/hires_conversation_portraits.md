# Hi-res conversation faces
Branch `feature/hires-conversation-portraits`, cut from `feature/hires-overlays` d080a608b (its one declared dependency). Card: `.agents/tasks/pm/cards/hires-conversation-portraits.md`. Registry block: `docs/sir/registry.md` section 40 (exultmsg 0x1480-0x148F). Edition T. Extends `docs/hires_overlays.md`. Board row T-7. Installed in batch 30 (29 Dec 2026; head `ba7ae3013`). Reviewed against the shipped code on 31 Dec 2026; the sections "Portrait views and face states" and "After batch 30" are new.
With the Options row **Hi-res conversation faces** on (manifest group `look/hud`, "Heads-up display", next to Hi-res overlays), the face shown in a conversation is drawn at the screen's own resolution instead of as an 8-bit picture blown up by the UI scaler. It works in Classic, Enhanced and Modern, for both speakers' slots. Off by default; off, the stock drawing runs and no layer or file is touched.
## How it works
- `Conversation::paint_faces` (Classic, the 320x200 `conv` layer) and `Mui_dialogue::paint_faces` (Enhanced and Modern, the portrait card) ask `Hires_face::show(slot, face, x, y, w, h, z)` for each face with the display rectangle the 8-bit face would fill. Classic converts its layer rectangle with the same destination the layer uses (`compute_ui_layer_dest`); the themed card passes its own rectangle (the integer-scale box, or the card's inside for large faces).
- `show` builds an image with the pure `Hires::compose_face` (`gumps/Hires_face_pass.cc`) and puts it in a layer of its own (`UiLayerMenus`, 1:1 with the display, one per slot, z above the face layer it replaces). While a native face shows, the caller skips its 8-bit drawing of that face; text, panel and answers are unchanged.
- The image comes from, in order: (1) a hi-res face for (face shape, frame) in the set, at the scale nearest the display ratio (display pixels per game pixel of the face); (2) the game's own face through Scale2x, Scale3x or Scale2x twice (the nearest of 2, 3, 4), then resampled. Either is fitted inside the rectangle with its proportions kept, centred. Translucent faces (Guardian, serpents) keep the classic layer's alpha rule.
- A face that has not changed (same face, frame, rectangle) is not built again. Nothing runs between paints.
- If nothing can be built (no frame, a layer cannot be made), `show` returns false and the stock face is drawn.
- Hiding: the conversation ending, the history view opening, a card no longer shown, a speaker's slot being emptied, or the option going off, each hide or destroy the layers. The last case is `Hires_face::refresh_config`, which re-reads the key and releases every layer when it is off.
## Data (the mod's patch folder)
`<PATCH>/hires_overlays.flx`, the file the HUD overlays use (see `hires_overlays.md` for the container). Faces use the `faces` source and one extension:
- Manifest row: `faces <face shape> <frame> <scale> <record>`. `<scale>` is art pixels per game pixel, 1 to 32 for `faces` (8 for the HUD sources). Several scales per face are allowed.
- Sprite record: the usual header `u16 w, u16 h, s16 hotx, s16 hoty`. If bit 15 of `w` is set the sprite has its **own palette**: `u8 n` (1-254), then `n` x `R,G,B,A`, then the PackBits indices (`0..n-1`, 255 transparent). Plain records are as before and use the set palette. `Assets::find` (HUD) refuses an own-palette record, `Assets::find_own` reads both.
- The sprite covers the face's whole bounding box at its proportions; the hotspot is ignored.
- No file, a file that is not a valid FLEX, a face with no row, or a damaged record: the face falls back to the game's art, scaled. Never blank.
`tools/mui/tests/hires/make_test_faces.py` writes a valid set (synthetic faces, or real pictures with `--from-image`) and is the reference writer for the mod's packer. The mod's packer, `tools/hires-faces/build_faces.py`, is the real writer: it reads each frame's own box from FACES.VGA, scales the portrait to the game height times 4 and 8, quantises each face to up to 254 colours (median cut, no dither) and writes `<mod>/data/hires_overlays.flx` (see "Portrait views and face states").
## Config keys and ids
| Key | Values | Default | Notes |
|---|---|---|---|
| `config/video/hires_overlays/conversation_faces` | `yes`, `no` | `no` | Options row "Hi-res conversation faces" (0x1480, help 0x1481), applies now, at the next face painted. Manifest row `display/hires_conversation_faces` in group `look/hud`. Separate from `hires_overlays/enabled` (the party display and shortcut bar). All three styles. |
Environment: `EXULT_HIRES_FACES=1|0` overrides the key (test hook).
Test commands (`conv-hires ...`, `conv-show-face SLOT SHAPE FRAME`, `conv-end-faces`): `clear`, `report`, `expect-layers N`, `expect-source set|game`, `expect-built N`, `expect-scale N`, `expect-slot SLOT yes|no`, `expect-size SLOT W H`, `expect-inside SLOT X Y W H`.
## Tests
- `make check`: `hires_overlay_test` (own-palette records, damaged records, scale limits, `fit_box`, `resize_nearest`, `compose_face` from a set and from game pixels).
- `tools/mui/tests/hires-portraits.sh`: `hires/portraits.mui` (the set, all three styles, both slots, kept faces, a damaged entry, history, option off) and `hires-portraits-noset.mui` twice (no file; a file that is not a FLEX).
- `tools/mui/tests/hires-portraits-off.sh BASE_WORKTREE`: stock-unchanged proof. Option off, Stefano's conversation and a two-face scene in Classic, Enhanced and Modern: classic layer dumps byte identical, screenshots matching the base build. The base build is `d080a608b` plus the two test-driver commands (no paint code).
- `tools/mui/tests/hires/shots.sh`: before and after captures, headless.
- Results at batch 30 (`.agents/tasks/batch30/batch-results.md`): ASan+UBSan: 0 reports over the 22 Mui scripts that cover the changed areas, the hi-res and portraits ones included; the portraits scripts pass (`hires/portraits.mui` 50 pass including the emptied-slot case, `hires-portraits-noset.mui` 8 pass twice); UI budget (rule 9), measured for the whole batch, not for this feature alone: the UI's own paint 0.1 to 0.8 ms p50 and 1.1 ms p95 at worst, first paint on open 7.9 to 39.0 ms (limit 40; the dialogue first paint is not reported by the kit), and one cell over the whole-frame p50 (1146x480 Modern quest journal, 15.5 against 14 ms) that is over by the same amount in the base build.
## Known limits
- A face layer is 8-bit with its own 254-colour table; photographic art can band slightly. A 32-bit layer would be a shared `imagewin` change and goes to Kiro first.
- Resampling is nearest neighbour: ship the scale nearest the display (4, 8, 16) rather than relying on large downscales.
- The themed panel shows the speaker's card only, so the second speaker's native face shows when that speaker is active.
- Pictures with a white edge inside the oval keep it; the packer should mask to the oval.
- Zero repaints while a face is held is by construction (a face with the same shape, frame and rectangle is not rebuilt), not a separate measurement.
## What's next
- Painted head-shoulders art for the new NPCs and the other faces still waiting (`still-needed.md` in the portraits folder); the packer picks each file up with `make -C mod both`.
- A 32-bit layer if banding matters.
- Full-body portraits as options for the conversation, paperdoll and Bestiary (board N40, planned, not started). Nothing in this feature shows them.
- Upstream with `hires-overlays`, once the UI layer work is upstream.
## Portrait views and face states
This section is about the data that feeds the feature, not the engine code. The engine matches on exactly (face shape, frame) and falls back to the game's own face (Scale2x/3x), never to frame 0, so one frame's art never stands in for another's. Per-frame art needs no engine change.
### The four portrait views
A portrait file is `<face>-<name>-f<frame>-<view>.png` in `~/Desktop/SIR/portraits/hires/`. The game has three portrait types and the folder holds four kinds of file (James, 29 and 30 Dec 2026):
| View | What it is | Used by the game |
|---|---|---|
| stock | The game's own low-res face (`faces.vga`, 67x75, SI palette), one PNG per (face, frame) in `portraits/stock/`. | Always. It is the face when hi-res is off, and the source of the Scale2x/3x fallback. |
| stock-hd (`-stock-hd`) | A hi-res, bitmap-style picture for a **new NPC only** (never a retail face), shrunk into the stock face (`stockhd.py` in the portraits generator, with the mod's `portrait_import` settings: figure box, retail oval mask, SI palette). | **A source only.** It is never shipped and never a fallback. The packer ignores it. A new NPC with no painted head-shoulders file shows its (shrunk) stock face. |
| head-shoulders HD (`-head-shoulders`) | The painted hi-res portrait, mostly 943x1056 or 864x1152, transparent background. | Yes: this is what the packer writes into `hires_overlays.flx` as `faces` rows at scales 4 and 8. |
| full-body HD (`-full-body`) | A full-length painted portrait. | **Not yet.** Nothing in the engine shows it. James wants it as Options choices for the conversation, paperdoll and Bestiary (board N40, planned). |
"Faithful" is no longer a view. Where several files exist for one slot, `picks.tsv` in the mod chooses (a plain file wins over `-alt`).
### Face states
One scheme for every character who looks different at different times (audit `.agents/tasks/portrait-audit/face-versions-audit.md`, built on `content/face-states`, 30 Dec 2026):
- A portrait is one (face, frame) pair. A **frame** is another look of the same person in the same form (Columna with her comb taken, Frigidazzi undressed, Batlin gloating, the Avatar's skin and sex). A different **form or voice** (beast, ghost, injured, a voice from a scroll) is its own face number. Different people are never frames of one face (the Ghost 277 frames are three people on one face, a known exception that B splits into faces of their own).
- The registry's `face` column is always the normal face. A new registry column `states` lists every look as `state=face/frame`, separated by `;`, a frame may be a range: `avatar: normal=0/0-5`, `ganton: normal=519/0;beast=337/0`.
- States: `normal`, `cured`, `beast`, `possessed`, `ghost`, `injured`, `dream`, `disguise`, `expression:<word>`. A `normal` entry must name the row's own face.
- Usecode reads the data through generated constants (`FACE_<KEY>`, `FACE_<KEY>_<STATE>`), never a face number. `monFaceFor` and `monHumanFaceFor` in `mon_beasts.uc` use them, so a cursed person who is cured shows their own human face, not a borrowed Pikeman.
- Shared state faces (beast heads 319-321, the Pikemen 271, 275 and 278, the automaton 298) are briefed as a species or role, and every user is listed. Look-alikes (Shamino and Lord British as twins, families, doubles) are in the mod's `portrait-groups.tsv`.
- The packer no longer needs a registry row to pack a face. It packs every face with a head-shoulders file, reads each frame's own box from FACES.VGA, and writes the state into the manifest's `state` column.
- Edition A keeps retail faces: a state naming a face of 318 or above is dropped for A.
Nothing here changes the engine. The engine data format (the `faces` manifest row and the sprite record) is as described above.
## After batch 30
- `ba7ae3013` (after this doc was first written): `Conversation::paint_faces` hides the native face of a slot that was emptied while the option is on in Classic. Before it, an emptied slot kept its native face. Covered by a new "remove one face" case in `hires/portraits.mui`.
- T-12 (batch 31): the three widening multiplications at `Hires_face.cc:189` are fixed on `fix/batch31-hygiene`. No change in behaviour.
- The mod set (`content/hires-faces`, packed by `make -C mod both`) is for beta 7 and is off by default in both editions. On 30 Dec the faces for 168, 169 and 170 were removed (wrong images) and the 66 new-NPC files that were head-shoulders became `-stock-hd`, so they show their stock face until painted.
## Status of this doc
Describes unannounced work (full-body portraits, the face-states scheme, the Gemini painting pipeline). It is committed on the local branch only. Do not push `feature/hires-conversation-portraits` with this commit until James announces the feature.
