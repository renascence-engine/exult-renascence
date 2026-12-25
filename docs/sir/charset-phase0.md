# Charset and font system: phase 0 inventory and test kit

Branch `feature/charset-phase0` (cut from sir-integration ba1879cfe). Card: `.agents/tasks/pm/cards/charset-support.md`. Design: `.agents/tasks/charset/design.md` revision 7. Registry block: `docs/sir/registry.md` section 38. No feature code is in this branch; it holds tests, data fixtures for the tests, a capture kit and three small self-test commands.

## Surface inventory (21 surfaces)

A box is ticked when `charset_phase0_test` finds the anchor string in the file. A new Font-family file with no row in `tools/sir/charset/surface-map.tsv` fails the test.

| | Surface | Origin | Class | Code path (file: anchor) |
|---|---|---|---|---|
| [x] | S1 Conversation lines | story | story | `usecode/conversation.cc`: `void Conversation::show_npc_message(const char* msg)`<br>`gumps/Mui_dialogue.cc`: `Mui_dialogue::Mui_dialogue(` |
| [x] | S2 Conversation answers | story | story | `usecode/conversation.cc`: `void Conversation::add_answer(const char* str)` |
| [x] | S3 Speaker and NPC names | story | story | `gumps/Stats_gump.cc`: `act->get_name()`<br>`gumps/Actor_gump.cc`: `sman->paint_text(2, text,` |
| [x] | S4 Barks | story | world | `effects.cc`: `Text_effect::Text_effect(` |
| [x] | S5 Item and object names | story | world or UI | `gamerend.cc`: `paint_text(2, text, xoff + 2, yoff + 2)`<br>`objs/objnames.cc`: `string Game_object::get_name() const` |
| [x] | S6 Spell names | story | UI | `gumps/Spellbook_gump.cc`: `sman->paint_text(5, text,` |
| [x] | S7 Signs and plaques | story | story + decor | `gumps/Sign_gump.cc`: `void Sign_gump::paint()` |
| [x] | S8 Classic books and scrolls | story | story | `gumps/Text_gump.cc`: `int Text_gump::paint_page(const TileRect& box, int start)` |
| [x] | S9 Readable books | story | story | `gumps/Mui_book.cc`: `Font_map::to_unicode` |
| [x] | S10 Journal, Codex, Library | story (mod data) | story body, UI headings | `gumps/Mui_quest_journal.cc`: `int paint_state(Mui_painter& p`<br>`gumps/Mui_codex_section.cc`: `Mui_codex_section::Mui_codex_section(` |
| [x] | S11 Mui themed windows | UI | UI | `gumps/Mui_window.cc`: `void Mui_window::paint_gump_box(`<br>`gumps/Mui_font.cc`: `Mui_text_font::Mui_text_font(std::shared_ptr<Mui_ttf_face> face` |
| [x] | S12 Classic gumps and menus | UI | UI | `shapes/font.cc`: `int Font::paint_text(`<br>`gumps/Gump_manager.cc`: `void Gump_manager::paint(bool modal)`<br>`exultmenu.cc`: `BaseGameInfo* ExultMenu::run()` |
| [x] | S13 Save names, name entry | user text | UI | `gumps/Newfile_gump.cc`: `void Newfile_gump::paint()`<br>`gamemgr/bggame.cc`: `max_name_len` |
| [x] | S14 Shortcut bar, overlays | UI | UI | `gumps/Custom_bar.cc`: `sink->text(t.c_str(), tx, ty,` |
| [x] | S15 exultmsg messages | UI | UI | `files/msgfile.cc`: `Text_msg_file_reader::Text_msg_file_reader(IDataSource& in`<br>`shapes/items.cc`: `void Setup_text(bool si, bool expansion, bool sibeta, Game_Language language, bool use_special_chars)` |
| [x] | S16 Credits, intro, end text | story | story | `txtscroll.cc`: `static void translate_menu_font_chars(std::string& line)`<br>`playscene.cc`: `font->draw_text(win->get_ib8(), x, y, parsed.text.c_str())` |
| [x] | S17 Notebook, journey log | user text | UI | `gumps/Notebook_gump.cc`: `void Notebook_gump::paint()` |
| [x] | S18 Read Aloud (TTS) | story and UI | none | `audio/Tts.cc`: `void Tts::say(const std::string& game_text, Speech_kind kind, const std::string& speaker_label)`<br>`audio/Voice_player.cc`: `translate_font_hex_to_utf8` |
| [x] | S19 Studio and tools | tool | none | `shapes/fontgen.cc`: `HAVE_FREETYPE2`<br>`tools/textpack.cc`: `main(` |
| [x] | S20 Developer text | UI | UI | `perf.cc`: `paint_text_fixedwidth`<br>`browser.cc`: `paint_text`<br>`audio/soundtest.cc`: `paint_text` |
| [x] | S21 Centre-screen status messages | UI | UI | `effects.cc`: `void Effects_manager::center_text(const char* msg)`<br>`gamewin.cc`: `Strings::SavingGame()` |

## Pins and reference models (`charset_phase0_test`, in `make check`)

| Finding | What the test holds |
|---|---|
| M1 | `route_model::route_for`: which classic classes take the service route, Mui always, pack alone never |
| M2 | z constants read from the source and the order ordinary gump < bark < text gump < modal < dragged < pointer; text gumps ignore the hint |
| M3 | `tests/sir/charset/legacy_overlay_seed.txt` against `translate_menu_font_chars` for six (game, language) cells in both modes |
| M4, M5 | call sites of the reload family per file, `Free_text()` first in `Setup_text`, `ToArray` delete, the language array, the start menu loop shape, the modal poll loop |
| M6 | structure of `Game_object::get_name` |
| M9 | the four typing conditions; `Translate_keyboard` 4-byte branch status |
| V9b, NIT 10 | every file naming the conversion functions is in the allowed set |
| Surfaces | 21 surface ids, each anchor found; every Font-family `.cc` has a row in `surface-map.tsv` |
| Mui_ttf | glyph cache is 4 MiB per face |

A failing pin means a fact the design relies on has moved. Update the design and `closure.md` on purpose, then the pin.

## Capture oracle (`tools/sir/charset`)

`oracle-run.sh OUTDIR [STYLE...]` runs the scenes in `scenes/` headless (SDL dummy driver, throwaway config and mod, no window, user saves and config untouched) and writes screenshots plus `manifest.sha256`. Run it with the base build and with the candidate and compare with `oracle-compare.sh BASE CANDIDATE`; with no pack and every option at default the manifests must be identical (rule 3, AC-1). `scenes.tsv` maps scenes to surfaces and lists the scenes the harness cannot drive yet. Needs `EXULT_BIN`; reads the game path from `~/Library/Preferences/exult.cfg` (read only). Environment: `GAME`, `SIZES`, `SCENES`, `FONTSET`, `LANGUAGE`.

New self-test commands used by the scenes: `text-bark TEXT`, `text-center TEXT` (`gumps/Mui_selftest.cc`) and `sign-read SHAPE LINE|LINE` (`gumps/Mui_book.cc`). They convert text with `translate_usecode_text`, as the usecode paths do.

Stability: two runs of one binary give identical manifests for 19 of the 27 captures; the other eight (themed name caret, dialogue and classic face animation, a moving creature in the world-text view) are listed with reasons in `tools/sir/charset/unstable.txt` and left out by `oracle-compare.sh`. Phase 4 and phase 6 add a region compare so the bark and centre-message regions can be checked even where the rest of the view moves.
