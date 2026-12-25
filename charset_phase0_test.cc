/*
 *  Charset and font system, phase 0 pins (engine-policy rules 3, 6 and 14).
 *
 *  No game state and no SDL. The test does two jobs:
 *   1. It pins facts about the base source tree that the charset design (revision 7) depends on, so a later
 *      phase cannot silently change them. A pin that fails means "the design's assumption moved: update the
 *      design (and the closure record) on purpose, then update the pin".
 *   2. It holds three small reference models that the phase 3 and 4 code is checked against: the route table
 *      (design D15, "Which classes are active"), the surface legacy overlay (D2 rule 6) and the layer z
 *      order (D6). Each model is evaluated against the data fixtures and the constants read from the source.
 *
 *  Review findings pinned here: M1 (route table), M2 (z order), M3 (credits overlay), M4 (live-switch call
 *  sites), M5 (start menu loop), M6 (item name composition), M9 (typing under defaults), NIT 10 (V9b sites).
 */
#include <algorithm>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <map>
#include <set>
#include <sstream>
#include <string>
#include <vector>

#ifndef CHARSET_SRCDIR
#	define CHARSET_SRCDIR "."
#endif

namespace fs = std::filesystem;

static int g_fail  = 0;
static int g_count = 0;

static void check(bool ok, const std::string& what) {
	++g_count;
	if (!ok) {
		++g_fail;
		std::cerr << "FAIL: " << what << "\n";
	}
}

static std::string slurp(const std::string& rel) {
	std::ifstream      in(fs::path(CHARSET_SRCDIR) / rel, std::ios::binary);
	std::ostringstream ss;
	ss << in.rdbuf();
	return ss.str();
}

static bool has(const std::string& text, const std::string& needle) {
	return text.find(needle) != std::string::npos;
}

static size_t count_of(const std::string& text, const std::string& needle) {
	size_t n = 0;
	for (size_t at = text.find(needle); at != std::string::npos; at = text.find(needle, at + needle.size())) {
		++n;
	}
	return n;
}

static std::vector<std::string> split(const std::string& s, char sep) {
	std::vector<std::string> out;
	std::string              cur;
	for (char c : s) {
		if (c == sep) {
			out.push_back(cur);
			cur.clear();
		} else {
			cur += c;
		}
	}
	out.push_back(cur);
	return out;
}

static std::vector<std::vector<std::string>> read_tsv(const std::string& rel) {
	std::vector<std::vector<std::string>> rows;
	std::istringstream                    in(slurp(rel));
	std::string                           line;
	while (std::getline(in, line)) {
		if (line.empty() || line[0] == '#') {
			continue;
		}
		rows.push_back(split(line, '\t'));
	}
	return rows;
}

/* ------------------------------------------------------------------------------------------------------ */
/* M1. Route model: which text classes take the service route (design D15, "Which classes are active").   */
/* ------------------------------------------------------------------------------------------------------ */
namespace route_model {
	enum class Kind {
		classic,
		mui
	};
	enum class Cls {
		story,
		ui,
		world,
		sign
	};
	enum class Route {
		stock,
		service
	};

	struct Cfg {
		bool font_story_set      = false;    // config/gameplay/text/font/story != default
		bool font_ui_set         = false;
		bool font_world_set      = false;
		bool story_lang_differs  = false;    // effective story language != the install's own language
		bool story_pack_fallback = false;    // the story language's pack names a non-empty fallback stack
		bool ui_pack_fallback    = false;    // the UI language's pack names a non-empty fallback stack
		bool render_native       = false;    // render = native, and the class stack holds an outline face
		bool force_service       = false;    // config/gameplay/text/force_service (test only)
		bool decor_file          = false;    // a patch-folder decor.txt differs from the seeded stock rows
		bool pack_installed      = false;    // a bundled or patch pack exists (must change nothing alone)
		bool phase2              = true;     // Mui is on the service from phase 2
	};

	Route route_for(Kind kind, Cls cls, const Cfg& c) {
		if (kind == Kind::mui) {
			return c.phase2 ? Route::service : Route::stock;
		}
		if (c.force_service) {
			return Route::service;
		}
		const bool story = c.font_story_set || c.story_lang_differs || c.story_pack_fallback || c.render_native;
		switch (cls) {
		case Cls::story:
			return story ? Route::service : Route::stock;
		case Cls::sign:
			return (story || c.decor_file) ? Route::service : Route::stock;
		case Cls::ui:
			return (c.font_ui_set || c.ui_pack_fallback || c.render_native) ? Route::service : Route::stock;
		case Cls::world:
			return (c.font_world_set || c.story_lang_differs || c.story_pack_fallback || c.render_native) ? Route::service
																										  : Route::stock;
		}
		return Route::stock;
	}

	static const char* name(Route r) {
		return r == Route::service ? "service" : "stock";
	}

	void run() {
		const Cls   classes[] = {Cls::story, Cls::ui, Cls::world, Cls::sign};
		const char* cname[]   = {"story", "ui", "world", "sign"};
		// Default config: every classic class is stock, every Mui surface is the service (compat mode).
		const Cfg def;
		for (int i = 0; i < 4; ++i) {
			check(route_for(Kind::classic, classes[i], def) == Route::stock,
				  std::string("default classic ") + cname[i] + " is stock");
			check(route_for(Kind::mui, classes[i], def) == Route::service, std::string("default mui ") + cname[i] + " is service");
		}
		// Before phase 2 a Mui window is stock too.
		Cfg pre;
		pre.phase2 = false;
		check(route_for(Kind::mui, Cls::ui, pre) == Route::stock, "mui before phase 2 is stock");
		// An installed pack alone changes nothing (only a selection that needs data does).
		Cfg packed;
		packed.pack_installed = true;
		for (int i = 0; i < 4; ++i) {
			check(route_for(Kind::classic, classes[i], packed) == Route::stock,
				  std::string("pack installed alone: classic ") + cname[i] + " stays stock");
		}

		// One knob at a time: the expected flips, as a table (story ui world sign), 1 = service.
		struct Case {
			const char* knob;
			Cfg         cfg;
			int         expect[4];
		};

		std::vector<Case> cases;
		{
			Cfg c;
			c.font_story_set = true;
			cases.push_back({
					"font/story set", c, {1, 0, 0, 1}
            });
		}
		{
			Cfg c;
			c.font_ui_set = true;
			cases.push_back({
					"font/ui set", c, {0, 1, 0, 0}
            });
		}
		{
			Cfg c;
			c.font_world_set = true;
			cases.push_back({
					"font/world set", c, {0, 0, 1, 0}
            });
		}
		{
			Cfg c;
			c.story_lang_differs = true;
			cases.push_back({
					"story language differs from the install", c, {1, 0, 1, 1}
            });
		}
		{
			Cfg c;
			c.story_pack_fallback = true;
			cases.push_back({
					"story pack with a fallback stack", c, {1, 0, 1, 1}
            });
		}
		{
			Cfg c;
			c.ui_pack_fallback = true;
			cases.push_back({
					"UI pack with a fallback stack", c, {0, 1, 0, 0}
            });
		}
		{
			Cfg c;
			c.render_native = true;
			cases.push_back({
					"render native with an outline face", c, {1, 1, 1, 1}
            });
		}
		{
			Cfg c;
			c.decor_file = true;
			cases.push_back({
					"decor.txt differs from the seeded rows", c, {0, 0, 0, 1}
            });
		}
		{
			Cfg c;
			c.force_service = true;
			cases.push_back({
					"force_service (test only)", c, {1, 1, 1, 1}
            });
		}
		for (const auto& cs : cases) {
			for (int i = 0; i < 4; ++i) {
				const Route got = route_for(Kind::classic, classes[i], cs.cfg);
				check(got == (cs.expect[i] ? Route::service : Route::stock),
					  std::string(cs.knob) + ": classic " + cname[i] + " is " + name(got));
				// Mui is the service whatever the knob says.
				check(route_for(Kind::mui, classes[i], cs.cfg) == Route::service, std::string(cs.knob) + ": mui is service");
			}
		}
	}
}    // namespace route_model

/* ------------------------------------------------------------------------------------------------------ */
/* M3. Surface legacy overlay for the credits (S16): seed rows against translate_menu_font_chars.          */
/* ------------------------------------------------------------------------------------------------------ */
namespace overlay_model {
	struct Row {
		std::string game;
		std::string lang;
		std::string mode;
		int         byte;
		unsigned    cp;
	};

	std::vector<Row> load() {
		std::vector<Row>   rows;
		std::istringstream in(slurp("tests/sir/charset/legacy_overlay_seed.txt"));
		std::string        line;
		while (std::getline(in, line)) {
			if (line.empty() || line[0] == '#') {
				continue;
			}
			std::istringstream ls(line);
			std::string        surf;
			std::string        arrow;
			std::string        cps;
			std::string        bytes;
			Row                r;
			ls >> surf >> r.game >> r.lang >> r.mode >> bytes >> arrow >> cps;
			if (surf != "S16" || arrow != "->" || cps.size() < 3) {
				check(false, "overlay seed: malformed row: " + line);
				continue;
			}
			r.byte = int(std::strtol(bytes.c_str(), nullptr, 16));
			r.cp   = unsigned(std::strtoul(cps.c_str() + 2, nullptr, 16));
			rows.push_back(r);
		}
		return rows;
	}

	// The rows that apply to one (game, language, mode).
	std::map<int, unsigned> applicable(
			const std::vector<Row>& rows, const std::string& game, const std::string& lang, const std::string& mode) {
		std::map<int, unsigned> out;
		for (const auto& r : rows) {
			const bool g = r.game == "any" || r.game == game;
			const bool l = r.lang == "any" || r.lang == lang;
			if (g && l && r.mode == mode) {
				check(out.find(r.byte) == out.end(),
					  "overlay: byte " + std::to_string(r.byte) + " mapped twice for " + game + "/" + lang + "/" + mode);
				out[r.byte] = r.cp;
			}
		}
		return out;
	}

	void run() {
		const std::string src = slurp("txtscroll.cc");
		// The pins: the function's constants, exactly as the design quotes them.
		check(has(src, "if (font_config == \"disabled\") {\n\t\treturn;"),
			  "txtscroll: disabled mode returns early (raw bytes stay)");
		check(has(src, "Game::get_game_type() == BLACK_GATE && Game::get_game_language() == Game_Language::GERMAN) {\n\t\tfrom1 = "
					   "0x03;\n\t\tfrom2 = 0x04;"),
			  "txtscroll: BG German uses 0x03 and 0x04");
		check(has(src, "Game::get_game_type() == BLACK_GATE && Game::get_game_language() == Game_Language::FRENCH) {\n\t\tfrom1 = "
					   "0x0F;\n\t\tfrom2 = 0x1F;"),
			  "txtscroll: BG French uses 0x0F and 0x1F");
		check(has(src, "// BG English/Spanish and SI\n\t\tfrom1 = 0x01;\n\t\tfrom2 = 0x02;"),
			  "txtscroll: BG English and Spanish and SI use 0x01 and 0x02");
		check(has(src, "c = static_cast<char>(0x8C);") && has(src, "c = static_cast<char>(0x8D);"),
			  "txtscroll: the frames are 0x8C and 0x8D");

		// Model of the function: the stored byte for TM and copyright after loading.
		struct Cell {
			const char* game;
			const char* lang;
			int         tm;
			int         cr;
		};

		const Cell cells[] = {
				{"bg", "en", 0x01, 0x02},
                {"bg", "es", 0x01, 0x02},
                {"bg", "fr", 0x0F, 0x1F},
				{"bg", "de", 0x03, 0x04},
                {"si", "en", 0x01, 0x02},
                {"si", "es", 0x01, 0x02}
        };
		const auto rows = load();
		check(rows.size() == 12, "overlay seed has 12 rows");
		for (const auto& cell : cells) {
			const std::string where = std::string(cell.game) + "/" + cell.lang;
			// not-disabled: the function maps the raw bytes to 0x8C and 0x8D, the overlay reads those.
			const auto nd = applicable(rows, cell.game, cell.lang, "not-disabled");
			check(nd.size() == 2 && nd.count(0x8C) && nd.at(0x8C) == 0x2122 && nd.count(0x8D) && nd.at(0x8D) == 0xA9,
				  where + ": not-disabled rows are 8C and 8D");
			// disabled: the raw bytes stay.
			const auto d = applicable(rows, cell.game, cell.lang, "disabled");
			check(d.size() == 2, where + ": disabled has exactly two rows");
			check(d.count(cell.tm) && d.at(cell.tm) == 0x2122, where + ": disabled TM byte");
			check(d.count(cell.cr) && d.at(cell.cr) == 0xA9, where + ": disabled copyright byte");
			// Both directions are one-to-one, so the reverse map to a frame is unambiguous (the law of D2 rule 3).
			std::set<unsigned> cps;
			for (const auto& kv : d) {
				cps.insert(kv.second);
			}
			check(cps.size() == d.size(), where + ": disabled map is a bijection");
		}
		// The review's counter-examples: in BG French and German, byte 0x01 is NOT the TM sign in disabled mode.
		const auto fr = applicable(rows, "bg", "fr", "disabled");
		const auto de = applicable(rows, "bg", "de", "disabled");
		check(fr.count(0x01) == 0 && fr.count(0x02) == 0, "bg/fr disabled: bytes 0x01 and 0x02 stay plain frames");
		check(de.count(0x01) == 0 && de.count(0x02) == 0, "bg/de disabled: bytes 0x01 and 0x02 stay plain frames");
		// No two bytes of any one condition set share a code point (the failure the review found).
		const auto              fr_all = applicable(rows, "bg", "fr", "disabled");
		std::map<unsigned, int> seen;
		for (const auto& kv : fr_all) {
			++seen[kv.second];
		}
		for (const auto& kv : seen) {
			check(kv.second == 1, "bg/fr disabled: code point U+" + std::to_string(kv.first) + " has one byte");
		}
	}
}    // namespace overlay_model

/* ------------------------------------------------------------------------------------------------------ */
/* M2. Layer z order (design D6).                                                                          */
/* ------------------------------------------------------------------------------------------------------ */
namespace z_model {
	void run() {
		const std::string gm  = slurp("gumps/Gump_manager.cc");
		const std::string eff = slurp("effects.cc");
		const std::string tgh = slurp("gumps/Text_gump.h");
		const std::string tgc = slurp("gumps/Text_gump.cc");
		const std::string mou = slurp("mouse.cc");
		const std::string drg = slurp("drag.cc");
		// Constants, as the design quotes them.
		check(has(gm, "constexpr int gump_layer_z_base = 1 << 18;"), "z: gump base is 1 << 18");
		check(has(gm, "gump_layer_z_stride          = 4;"), "z: gump stride is 4");
		check(has(gm, "gump_layer_text_tier_offset  = 1 << 16;"), "z: text tier offset is 1 << 16");
		check(has(gm, "gump_layer_modal_tier_offset = 1 << 17;"), "z: modal tier offset is 1 << 17");
		check(has(eff, "constexpr int text_effect_layer_z = (1 << 18) + (1 << 16);"), "z: bark layer z is base + (1 << 16)");
		check(has(tgh, "text_gump_layer_z = (1 << 18) + (1 << 16) + 1;"), "z: Text_gump render layer is bark z + 1");
		check(has(mou, "1 << 20"), "z: mouse pointer layer is at 1 << 20");
		check(has(drg, "render_gump_to_layer(gump, 1 << 19)"), "z: a dragged gump is at 1 << 19");
		// Text gumps take the constant, not the hint (M2: two text gumps tie).
		check(has(tgc, "create_layer(typeid(*this).name(), w, h, 255, 0, text_gump_layer_z)")
					  && has(tgc, "layer_set_z(render_layer, text_gump_layer_z)"),
			  "z: Text_gump draws at the shared constant (two open text gumps tie)");
		check(!has(tgc, "set_layer_z_hint"), "z: Text_gump does not read the z hint today");
		check(has(gm, "g->set_layer_z_hint(gump_layer_z_base + z_tier_offset_for(g) + idx * gump_layer_z_stride);"),
			  "z: ordinary gumps get base + tier + idx * stride as a hint");
		check(has(gm, "dynamic_cast<const Scroll_gump*>(g) != nullptr || dynamic_cast<const Sign_gump*>(g) != nullptr")
					  && has(gm, "dynamic_cast<const Book_gump*>(g) != nullptr"),
			  "z: the text tier is Scroll_gump, Sign_gump and Book_gump");
		// The model, from the constants above.
		const long base     = 1L << 18;
		const long stride   = 4;
		const long text     = 1L << 16;
		const long modal    = 1L << 17;
		const long bark     = base + text;
		const long tg       = base + text + 1;
		const long drag     = 1L << 19;
		const long ptr      = 1L << 20;
		auto       ordinary = [&](long idx) {
            return base + idx * stride;
		};
		auto text_hint = [&](long idx) {
			return base + text + idx * stride;
		};
		auto modal_z = [&](long idx) {
			return base + modal + idx * stride;
		};
		// Base order: ordinary gump < bark < text gump < modal < dragged < pointer.
		for (long idx : {0L, 1L, 7L, 100L, 16383L}) {
			check(ordinary(idx) < bark, "z: ordinary gump idx " + std::to_string(idx) + " is below a bark");
		}
		check(ordinary(16384) == bark, "z: the ordinary tier meets the bark z at idx 16384 (out of reach in practice)");
		check(bark < tg, "z: a bark is below a text gump");
		for (long idx : {0L, 3L, 100L}) {
			check(tg < modal_z(idx), "z: a text gump is below a modal at idx " + std::to_string(idx));
		}
		check(modal_z(8) < drag && drag < ptr, "z: modal < dragged < pointer");
		// The collision the review found: a text gump's hint at idx 0 equals the bark z.
		check(text_hint(0) == bark, "z: a text gump's hint at idx 0 equals the bark z");
		// Design rule (revision 7): on the active route a text gump's art is at hint + 1 and its native text at art + 1.
		// At idx 0 this is the constant, so a single text gump is unchanged; each next gump steps by the stride.
		auto active_art = [&](long idx) {
			return text_hint(idx) + 1;
		};
		auto active_text = [&](long idx) {
			return active_art(idx) + 1;
		};
		check(active_art(0) == tg, "z: active route, idx 0 text gump art equals the stock constant");
		for (long idx = 0; idx < 6; ++idx) {
			check(active_art(idx) < active_text(idx), "z: native text above its own text gump art");
			check(active_text(idx) < active_art(idx + 1), "z: native text below the next text gump's art");
			check(active_art(idx) > bark, "z: active text gump art stays above a bark");
			check(ordinary(idx) + 1 < ordinary(idx + 1), "z: an ordinary gump's text layer (z + 1) is below the next gump");
		}
	}
}    // namespace z_model

/* ------------------------------------------------------------------------------------------------------ */
/* M4 and M5. The stock live switch, and the start menu loop.                                              */
/* ------------------------------------------------------------------------------------------------------ */
static size_t count_tokens(const std::string& text, const std::vector<std::string>& tokens) {
	size_t n = 0;
	for (const auto& t : tokens) {
		n += count_of(text, t);
	}
	return n;
}

static void live_switch_pins() {
	// Every call of the message-reload family, per file. A new site fails here until the design lists it.
	const std::vector<std::string>      toks     = {"Game::setup_text(", "Game::setup_fonts(", "Free_text()", "Setup_text("};
	const std::map<std::string, size_t> expected = {
			{"gumps/GameDisplayOptions_gump.cc", 3}, // :521 setup_text, :528 setup_fonts, :530 setup_text
			{						"exult.cc", 3}, // :511 Free_text, :1131 setup_text, :1229 Free_text
			{					"exultmenu.cc", 2}, // :232 and :444 setup_text
			{						 "game.cc", 1}, // :217 Setup_text(...)
			{				 "shapes/items.cc", 5}, // 4 Setup_text definitions and calls + Free_text definition
	};
	for (const auto& kv : expected) {
		const std::string t = slurp(kv.first);
		check(!t.empty(), "live switch: " + kv.first + " is readable");
		const size_t n = count_tokens(t, toks);
		check(n >= kv.second, "live switch: " + kv.first + " keeps its reload sites (found " + std::to_string(n) + ")");
	}
	const std::string gdo = slurp("gumps/GameDisplayOptions_gump.cc");
	check(has(gdo, "const char* langcodes[] = {\"\", \"en\", \"fr\", \"de\", \"es\"};"),
		  "M4: the language list is the fixed en/fr/de/es array");
	check(has(gdo, "Game::setup_fonts();") && has(gdo, "// Re-translate text messages with the correct UTF-8 map"),
		  "M4: the stock Options page reloads the font set and the text live");
	// The themed page applies through the classic page's apply path, it does not call the reload itself.
	check(!has(slurp("gumps/Mui_options.cc"), "setup_text(") && !has(slurp("gumps/Mui_options_model.cc"), "setup_text("),
		  "M4: Mui_options.cc and Mui_options_model.cc call no reload function directly");
	check(has(slurp("gumps/Mui_options.cc"), "The display page reloads the game text (language, fonts)"),
		  "M4: Mui_options.cc rebuilds its models after the display page applied");
	const std::string items = slurp("shapes/items.cc");
	check(has(items, "void Setup_text(bool si, bool expansion, bool sibeta, Game_Language language, bool use_special_chars) "
					 "{\n\tFree_text();\n\ttext_load_counter++;"),
		  "M4: Setup_text frees the message vectors first (the dangling-pointer hazard of a stock live switch)");
	check(has(slurp("shapes/items.h"), "delete cached_array;"),
		  "M4: ToArray deletes its cached array when the load counter changes");
	const std::string game = slurp("game.cc");
	check(has(game, "if (value == \"en\") {") && has(game, "value == \"fr\"") && has(game, "value == \"de\"")
				  && has(game, "value == \"es\""),
		  "M4: get_game_message_language knows only en, fr, de, es");
	check(has(slurp("exult_constants.h"), "enum class Game_Language {\n\tENGLISH,\n\tFRENCH,    // Black Gate only\n\tGERMAN,    "
										  "// Black Gate only\n\tSPANISH"),
		  "M4: Game_Language is the four original languages (the registry never extends it)");
	// M5: the start menu loop and its apply point.
	const std::string em = slurp("exultmenu.cc");
	check(has(em, "BaseGameInfo* ExultMenu::run() {\n\t// Load text messages for translatable text\n\tGame::setup_text();"),
		  "M5: ExultMenu::run loads the text once before its loop");
	check(has(em, "const int choice = menu->handle_events(gwin);") && has(em, "} while (sel_game == nullptr);"),
		  "M5: the start menu loop returns to its head after each sub-screen");
	check(has(em, "case -4:    // Setup\n\t\t\tmenu_scene.reset();") && has(em, "menu.reset();\n\t\t\tbreak;"),
		  "M5: a sub-screen resets the menu object so its labels are rebuilt");
	check(has(em, "menu = create_main_menu(first_game);"), "M5: create_main_menu rebuilds the menu from get_text_msg");
	// SP2: the modal loop.
	const std::string gm = slurp("gumps/Gump_manager.cc");
	check(has(gm, "while (!escaped && !gump->is_done() && SDL_PollEvent(&event)) {"), "SP2: do_modal_gump polls events in a loop");
	check(has(slurp("usecode/ucinternal.h"), "bool in_usecode() override {    // Currently in a usecode function?"),
		  "SP2: in_usecode is defined in ucinternal.h");
}

/* ------------------------------------------------------------------------------------------------------ */
/* M6. Item name composition (Game_object::get_name).                                                      */
/* ------------------------------------------------------------------------------------------------------ */
static void item_name_pins() {
	const std::string t = slurp("objs/objnames.cc");
	check(has(t, "string Game_object::get_name() const {"), "M6: get_name exists");
	check(count_of(t, "get_misc_name(") == 5,
		  "M6: get_name reads misc_names at 5 places (found " + std::to_string(count_of(t, "get_misc_name(")) + ")");
	check(count_of(t, "get_item_name(") == 1, "M6: get_name reads item_names at 1 place");
	check(has(t, "return other + msg;") && has(t, "return msg + other;"),
		  "M6: the composed forms put the NPC name before or after the message by type bit 0");
	check(has(t, "other = npc->get_npc_name_string();"), "M6: the body and urn forms insert an NPC name");
	check(has(t, "if (strchr(name, '/') == nullptr) {"), "M6: plural handling is a '/' split inside the name string");
	check(has(t, "quantity = quality & 0x7f;"), "M6: quantity comes from the quality field");
}

/* ------------------------------------------------------------------------------------------------------ */
/* M9. Typing under default config.                                                                        */
/* ------------------------------------------------------------------------------------------------------ */
static void typing_pins() {
	const std::string mw = slurp("gumps/Mui_widgets.cc");
	check(has(mw, "if (unicode >= ' ' && unicode < 256 && unicode != 127) {") && has(mw, "const char c = char(unicode);")
				  && has(mw, "return insert(std::string(1, c));"),
		  "M9: the Mui text widget inserts one byte for a code point below 256 (e-acute becomes 0xE9)");
	check(has(slurp("gumps/Newfile_gump.cc"), "if (unicode < 256 && isascii(unicode)) {"),
		  "M9: Newfile_gump accepts ASCII only (e-acute is dropped)");
	check(has(slurp("gamemgr/bggame.cc"), "if ((keysym_unicode & 0xFF80) == 0) {"),
		  "M9: the avatar name entry accepts 7-bit ASCII only");
	check(has(slurp("gumps/Notebook_gump.cc"), "if (unicode >= 256 || !isascii(unicode)) {"),
		  "M9: the notebook accepts ASCII only");
	// Translate_keyboard: today's 4-byte branch tests text[1] three times (phase 1 fixes it; either form passes).
	const std::string ex = slurp("exult.cc");
	const bool        bug
			= has(ex, "(event.text.text[1] & 0xC0) == 0x80 && (event.text.text[1] & 0xC0) == 0x80\n\t\t\t\t&& (event.text.text[1] "
					  "& 0xC0) == 0x80)");
	const bool fixed
			= has(ex, "(event.text.text[1] & 0xC0) == 0x80 && (event.text.text[2] & 0xC0) == 0x80\n\t\t\t\t&& (event.text.text[3] "
					  "& 0xC0) == 0x80)");
	check(bug != fixed, "M9: Translate_keyboard 4-byte branch is either the known bug or the phase 1 fix");
	std::cout << "note: Translate_keyboard 4-byte branch is " << (fixed ? "fixed" : "the known bug (phase 1 fixes it)") << "\n";
}

/* ------------------------------------------------------------------------------------------------------ */
/* Unverified assumptions of the review: Mui_ttf cache size.                                               */
/* ------------------------------------------------------------------------------------------------------ */
static void ttf_pins() {
	check(has(slurp("gumps/Mui_ttf.cc"), "constexpr size_t cache_limit_bytes = size_t(4) << 20;    // Per face, glyph bitmaps."),
		  "Mui_ttf glyph cache is 4 MiB per face (the design's 8 MiB default changes eviction only)");
}

/* ------------------------------------------------------------------------------------------------------ */
/* NIT 10 and V9b. The conversion and legacy-decode sites, and the Font-family surface map.                */
/* ------------------------------------------------------------------------------------------------------ */
static bool skip_dir(const std::string& name) {
	return name == ".git" || name == "autom4te.cache" || name == "tools" || name == "mapedit" || name == "third_party"
		   || name == "android" || name == "ios" || name == "macosx" || name == "msvcstuff" || name == "win32" || name == ".deps"
		   || name == ".libs";
}

static std::vector<std::string> source_files() {
	std::vector<std::string> out;
	const fs::path           root(CHARSET_SRCDIR);
	for (auto it = fs::recursive_directory_iterator(root, fs::directory_options::skip_permission_denied);
		 it != fs::recursive_directory_iterator(); ++it) {
		if (it->is_directory()) {
			if (skip_dir(it->path().filename().string())) {
				it.disable_recursion_pending();
			}
			continue;
		}
		const fs::path& p = it->path();
		if (p.extension() == ".cc" || p.extension() == ".h") {
			std::string rel = fs::relative(p, root).generic_string();
			if (rel == "charset_phase0_test.cc") {
				continue;
			}
			out.push_back(rel);
		}
	}
	std::sort(out.begin(), out.end());
	return out;
}

static void site_pins() {
	const std::vector<std::string> files = source_files();
	check(files.size() > 500, "source walk found the tree (" + std::to_string(files.size()) + " files)");

	// V9b. Each token, the files that mention it and how many lines. The list is the D2 "complete list".
	struct Site {
		const char* file;
		const char* token;
		size_t      n;    // lines containing the token
	};

	const Site expected[] = {
			{  "usecode/intrinsics.cc",     "translate_usecode_text(", 3},
			{  "usecode/ucinternal.cc",     "translate_usecode_text(", 2},
			{"usecode/conversation.cc",     "translate_usecode_text(", 3},
			{      "gumps/Mui_font.cc", "translate_utf8_to_font_hex(", 2},
			{      "gumps/Mui_font.cc", "translate_font_hex_to_utf8(", 1},
			{      "gumps/Mui_font.cc",                  "to_unicode", 3},
			{      "gumps/Mui_book.cc",                  "to_unicode", 1}, // NIT 10: the site the first list omitted
			{           "audio/Tts.cc", "translate_font_hex_to_utf8(", 1},
			{  "audio/Voice_player.cc", "translate_font_hex_to_utf8(", 1},
			{        "audio/Speech.cc",                "byte_to_utf8", 2},
			{     "shapes/font_map.cc", "translate_utf8_to_font_hex(", 2},
	};
	std::map<std::string, std::map<std::string, size_t>> seen;    // token -> file -> lines
	const std::vector<std::string>                       tokens = {
            "translate_usecode_text(", "translate_utf8_to_font_hex(", "translate_font_hex_to_utf8(", "to_unicode", "byte_to_utf8"};
	for (const auto& f : files) {
		std::ifstream in(fs::path(CHARSET_SRCDIR) / f, std::ios::binary);
		std::string   line;
		while (std::getline(in, line)) {
			for (const auto& tk : tokens) {
				if (has(line, tk)) {
					++seen[tk][f];
				}
			}
		}
	}
	for (const auto& s : expected) {
		const auto& m = seen[s.token];
		auto        f = m.find(s.file);
		check(f != m.end() && f->second >= s.n, std::string("V9b: ") + s.file + " has the site(s) of " + s.token);
	}
	// Any file with a token that is not in the allowed set fails: a new conversion site needs a design entry first.
	// gumps/Mui_selftest.cc is the test driver: its text-bark and text-center commands convert as the usecode paths do.
	const std::set<std::string> allowed
			= {"usecode/intrinsics.cc",    "usecode/ucinternal.cc", "usecode/conversation.cc", "gumps/Mui_font.cc",
			   "gumps/Mui_font.h",         "gumps/Mui_book.cc",     "gumps/Mui_book_layout.h", "gumps/Mui_book_layout_test.cc",
			   "gumps/Mui_book_layout.cc", "audio/Tts.cc",          "audio/Voice_player.cc",   "audio/Speech.cc",
			   "audio/Speech.h",           "audio/Speech_test.cc",  "shapes/font_map.cc",      "shapes/font_map.h",
			   "files/msgfile.cc",         "files/msgfile.h",       "gumps/Mui_selftest.cc"};
	for (const auto& tk : tokens) {
		for (const auto& kv : seen[tk]) {
			check(allowed.count(kv.first) == 1, "V9b: " + kv.first + " mentions " + tk + " but is not in the design's site list");
		}
	}
	// The surface map: every .cc that calls the Font family, Mui_text_font or Mui_painter has a row.
	std::set<std::string> mapped;
	for (const auto& r : read_tsv("tools/sir/charset/surface-map.tsv")) {
		check(r.size() >= 3, "surface-map: a row has 4 columns");
		if (r.size() >= 3) {
			mapped.insert(r[0]);
			check(fs::exists(fs::path(CHARSET_SRCDIR) / r[0]), "surface-map: " + r[0] + " exists");
		}
	}
	const char* fam[]      = {"paint_text(",     "get_text_width(",        "get_text_height(",           "get_text_baseline(",
							  "paint_text_box(", "paint_text_fixedwidth(", "paint_text_box_fixedwidth(", "draw_text(",
							  "draw_text_box("};
	size_t      font_files = 0;
	for (const auto& f : files) {
		if (fs::path(f).extension() != ".cc") {
			continue;
		}
		const std::string t    = slurp(f);
		bool              uses = false;
		for (const char* tk : fam) {
			if (has(t, tk)) {
				uses = true;
				break;
			}
		}
		if (uses) {
			++font_files;
		}
		if (uses || has(t, "Mui_text_font") || has(t, "Mui_painter")) {
			check(mapped.count(f) == 1, "surface-map: " + f + " calls the text family and has no surface row");
		}
	}
	check(font_files >= 50, "V9: at least 50 files call the Font family (found " + std::to_string(font_files) + ")");
	// The surface inventory: 21 surfaces, each anchor found in its file.
	std::set<std::string> ids;
	for (const auto& r : read_tsv("tools/sir/charset/surfaces.tsv")) {
		if (r.size() < 7) {
			check(false, "surfaces.tsv: a row has 7 columns");
			continue;
		}
		ids.insert(r[0]);
		const std::string t = slurp(r[4]);
		check(!t.empty() && has(t, r[5]), "surface " + r[0] + ": anchor `" + r[5] + "` found in " + r[4]);
	}
	check(ids.size() == 21, "surfaces.tsv lists 21 surfaces (found " + std::to_string(ids.size()) + ")");
	for (int i = 1; i <= 21; ++i) {
		check(ids.count("S" + std::to_string(i)) == 1, "surfaces.tsv has S" + std::to_string(i));
	}
}

int main() {
	route_model::run();
	overlay_model::run();
	z_model::run();
	live_switch_pins();
	item_name_pins();
	typing_pins();
	ttf_pins();
	site_pins();
	if (g_fail != 0) {
		std::cerr << "charset_phase0_test: " << g_fail << " of " << g_count << " checks failed\n";
		return 1;
	}
	std::cout << "charset_phase0_test: all " << g_count << " checks passed\n";
	return 0;
}
