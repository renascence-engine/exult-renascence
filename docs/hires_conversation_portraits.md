# Hi-res conversation faces
Branch `feature/hires-conversation-portraits`, cut from `feature/hires-overlays` d080a608b (its one declared dependency). Card: `.agents/tasks/pm/cards/hires-conversation-portraits.md`. Registry block: `docs/sir/registry.md` section 40 (exultmsg 0x1480-0x148F). Edition T. Extends `docs/hires_overlays.md`.
With **Options > Display > Hi-res conversation faces** on, the face shown in a conversation is drawn at the screen's own resolution instead of as an 8-bit picture blown up by the UI scaler. It works in Classic, Enhanced and Modern, for both speakers' slots. Off by default; off, the stock drawing runs and no layer or file is touched.
## How it works
- `Conversation::paint_faces` (Classic, the 320x200 `conv` layer) and `Mui_dialogue::paint_faces` (Enhanced and Modern, the portrait card) ask `Hires_face::show(slot, face, x, y, w, h, z)` for each face with the display rectangle the 8-bit face would fill. Classic converts its layer rectangle with the same destination the layer uses (`compute_ui_layer_dest`); the themed card passes its own rectangle (the integer-scale box, or the card's inside for large faces).
- `show` builds an image with the pure `Hires::compose_face` (`gumps/Hires_face_pass.cc`) and puts it in a layer of its own (`UiLayerMenus`, 1:1 with the display, one per slot, z above the face layer it replaces). While a native face shows, the caller skips its 8-bit drawing of that face; text, panel and answers are unchanged.
- The image comes from, in order: (1) a hi-res face for (face shape, frame) in the set, at the scale nearest the display ratio (display pixels per game pixel of the face); (2) the game's own face through Scale2x, Scale3x or Scale2x twice (the nearest of 2, 3, 4), then resampled. Either is fitted inside the rectangle with its proportions kept, centred. Translucent faces (Guardian, serpents) keep the classic layer's alpha rule.
- A face that has not changed (same face, frame, rectangle) is not built again. Nothing runs between paints.
- If nothing can be built (no frame, a layer cannot be made), `show` returns false and the stock face is drawn.
- Hiding: the conversation ending, the history view opening, a card no longer shown, or the option going off, each hide or destroy the layers.
## Data (the mod's patch folder)
`<PATCH>/hires_overlays.flx`, the file the HUD overlays use (see `hires_overlays.md` for the container). Faces use the `faces` source and one extension:
- Manifest row: `faces <face shape> <frame> <scale> <record>`. `<scale>` is art pixels per game pixel, 1 to 32 for `faces` (8 for the HUD sources). Several scales per face are allowed.
- Sprite record: the usual header `u16 w, u16 h, s16 hotx, s16 hoty`. If bit 15 of `w` is set the sprite has its **own palette**: `u8 n` (1-254), then `n` x `R,G,B,A`, then the PackBits indices (`0..n-1`, 255 transparent). Plain records are as before and use the set palette. `Assets::find` (HUD) refuses an own-palette record, `Assets::find_own` reads both.
- The sprite covers the face's whole bounding box at its proportions; the hotspot is ignored.
- No file, a file that is not a valid FLEX, a face with no row, or a damaged record: the face falls back to the game's art, scaled. Never blank.
`tools/mui/tests/hires/make_test_faces.py` writes a valid set (synthetic faces, or real pictures with `--from-image`) and is the reference writer for the mod's packer. Packing the real portraits (quantise to 254 colours per face, scales such as 4, 8 and 16 for a 1072x1200 portrait over a 67x75 game face) is a follow-up in the mod.
## Config keys and ids
| Key | Values | Default | Notes |
|---|---|---|---|
| `config/video/hires_overlays/conversation_faces` | `yes`, `no` | `no` | Options > Display, row "Hi-res conversation faces" (0x1480, help 0x1481). Applies at the next face painted. All three styles. |
Environment: `EXULT_HIRES_FACES=1|0` overrides the key (test hook). Manifest row `display/hires_conversation_faces`.
Test commands (`conv-hires ...`, `conv-show-face SLOT SHAPE FRAME`, `conv-end-faces`): `clear`, `report`, `expect-layers N`, `expect-source set|game`, `expect-built N`, `expect-scale N`, `expect-slot SLOT yes|no`, `expect-size SLOT W H`, `expect-inside SLOT X Y W H`.
## Tests
- `make check`: `hires_overlay_test` (own-palette records, damaged records, scale limits, `fit_box`, `resize_nearest`, `compose_face` from a set and from game pixels).
- `tools/mui/tests/hires-portraits.sh`: `hires-portraits.mui` (the set, all three styles, both slots, kept faces, a damaged entry, history, option off) and `hires-portraits-noset.mui` twice (no file; a file that is not a FLEX).
- `tools/mui/tests/hires-portraits-off.sh BASE_WORKTREE`: stock-unchanged proof. Option off, Stefano's conversation and a two-face scene in Classic, Enhanced and Modern: classic layer dumps byte identical, screenshots matching the base build. The base build is `d080a608b` plus the two test-driver commands (no paint code).
- `tools/mui/tests/hires/shots.sh`: before and after captures, headless.
## Known limits
- A face layer is 8-bit with its own 254-colour table; photographic art can band slightly. A 32-bit layer would be a shared `imagewin` change and goes to Kiro first.
- Resampling is nearest neighbour: ship the scale nearest the display (4, 8, 16) rather than relying on large downscales.
- The themed panel shows the speaker's card only, so the second speaker's native face shows when that speaker is active.
- Pictures with a white edge inside the oval keep it; the packer should mask to the oval.
- UI budget timings (first paint 40 ms, zero repaints while held) are measured at integration for the batch.
## What's next
- The mod packs the portraits (the follow-up) and ships `hires_overlays.flx` with `faces` rows.
- Hand-cleaned or AI portraits per scale; a 32-bit layer if banding matters.
- Upstream with `hires-overlays`, once the UI layer work is upstream.
