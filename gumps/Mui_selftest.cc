/*
Copyright (C) 2026 The Exult Team

This program is free software; you can redistribute it and/or
modify it under the terms of the GNU General Public License
as published by the Free Software Foundation; either version 2
of the License, or (at your option) any later version.

This program is distributed in the hope that it will be useful,
but WITHOUT ANY WARRANTY; without even the implied warranty of
MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
GNU General Public License for more details.

You should have received a copy of the GNU General Public License
along with this program; if not, write to the Free Software
Foundation, Inc., 59 Temple Place - Suite 330, Boston, MA  02111-1307, USA.
*/

#ifdef HAVE_CONFIG_H
#	include <config.h>
#endif

#include "Mui_selftest.h"

#include "Audio.h"
#include "Configuration.h"
#include "Controller.h"
#include "Custom_bar.h"
#include "GameDisplayOptions_gump.h"
#include "Gamemenu_gump.h"
#include "Gump_button.h"
#include "Gump_manager.h"
#include "Hires_overlay.h"
#include "Inv_test.h"
#include "Mui_book.h"
#include "Mui_cheats.h"
#include "Mui_dialogue.h"
#include "Mui_dialogue_test.h"
#include "Mui_item_tip.h"
#include "Mui_journey_log.h"
#include "Mui_keys_model.h"
#include "Mui_options_model.h"
#include "Mui_painter.h"
#include "Mui_quest_journal.h"
#include "Mui_router.h"
#include "Mui_settings_manifest.h"
#include "Mui_window.h"
#include "Mui_world_map.h"
#include "Newfile_gump.h"
#include "Text_gump.h"
#include "VideoOptions_gump.h"
#include "Yesno_gump.h"
#include "actors.h"
#include "audiomix.h"
#include "cheat.h"
#include "cheat_weather.h"
#include "chunks.h"
#include "codexlog.h"
#include "combat_opts.h"
#include "conversation.h"
#include "databuf.h"
#include "effects.h"
#include "environment.h"
#include "exult.h"
#include "fnames.h"
#include "game.h"
#include "gameclk.h"
#include "gamedoctor.h"
#include "gamemap.h"
#include "gamewin.h"
#include "health_bars_core.h"
#include "ibuf8.h"
#include "keyactions.h"
#include "keys.h"
#include "listfiles.h"
#include "lut_look.h"
#include "mouse.h"
#include "npc_slot.h"
#include "palette.h"
#include "party.h"
#include "questlog.h"
#include "schedule.h"
#include "seasons.h"
#include "shadedlight.h"
#include "shadedweather.h"
#include "smoothzoom.h"
#include "touchui.h"
#include "tqueue.h"
#include "ucmachine.h"
#include "ui_frame_timing.h"
#include "utils.h"
#include "vgafile.h"

#include <SDL3/SDL.h>

#include <chrono>
#include <cmath>
#include <cstdlib>
#include <fstream>
#include <iostream>
#include <map>
#include <set>
#include <sstream>
#include <string>
#include <thread>
#include <typeinfo>
#include <vector>

#if defined(__GNUG__)
#	include <cxxabi.h>
#endif

// Save game compression level (exult.cc).
extern int save_compression;

namespace {
	struct State {
		bool                                   init    = false;
		bool                                   enabled = false;
		bool                                   done    = false;
		std::vector<std::string>               lines;
		size_t                                 pc          = 0;
		uint32                                 next_time   = 0;
		int                                    saves_noted = 0;    // note-saves
		int                                    pass        = 0;
		int                                    fail        = 0;
		bool                                   log_open    = false;    // Log the next gump seen.
		std::string                            last_opened;
		Mui_window*                            window         = nullptr;
		bool                                   mod_set        = false;
		bool                                   restored       = false;    // Last Journey Log loaded a game.
		bool                                   escape_classic = false;    // Escape the next text-mode cheat menu.
		std::string                            last_number;               // Result of prompt-number.
		std::string                            last_answer;               // Result of ask.
		int                                    frame_x = 0;               // Frame position before drag-title.
		int                                    frame_y = 0;
		std::map<std::string, Mui_frame_rects> frames;      // frame-metrics-store.
		std::map<std::string, std::string>     noted;       // note-widget.
		std::string                            tip_last;    // tip-item and tip-npc: the lines of the last rich tooltip.
	};

	State& state() {
		static State st;
		if (st.init) {
			return st;
		}
		st.init            = true;
		const char* script = std::getenv("EXULT_MUI_TEST");
		if (!script || !*script) {
			return st;
		}
		std::ifstream in(script);
		if (!in) {
			std::cout << "MUI-TEST FAIL script " << script << " got unreadable" << std::endl;
			st.fail++;
			st.enabled = true;
			return st;
		}
		std::string line;
		while (std::getline(in, line)) {
			const auto b = line.find_first_not_of(" \t\r");
			if (b == std::string::npos || line[b] == '#') {
				continue;
			}
			const auto e = line.find_last_not_of(" \t\r");
			line         = line.substr(b, e - b + 1);
			// Expand ${NAME} from the environment.
			for (size_t pos = line.find("${"); pos != std::string::npos; pos = line.find("${", pos)) {
				const size_t end = line.find('}', pos);
				if (end == std::string::npos) {
					break;
				}
				const char*       val = std::getenv(line.substr(pos + 2, end - pos - 2).c_str());
				const std::string rep = val ? val : "";
				line.replace(pos, end - pos + 1, rep);
				pos += rep.size();
			}
			st.lines.push_back(line);
		}
		st.enabled        = true;
		int         secs  = 90;
		const char* t_env = std::getenv("EXULT_MUI_TEST_TIMEOUT");
		if (t_env && std::atoi(t_env) > 0) {
			secs = std::atoi(t_env);
		}
		std::thread([secs] {
			std::this_thread::sleep_for(std::chrono::seconds(secs));
			std::cout << "MUI-TEST FAIL watchdog got timeout after " << secs << " s" << std::endl;
			std::cout.flush();
			std::_Exit(124);
		}).detach();
		std::cout << "MUI-TEST info script " << script << " (" << st.lines.size() << " commands)" << std::endl;
		return st;
	}

	void expect(bool ok, const std::string& what, const std::string& got) {
		State& st = state();
		if (ok) {
			st.pass++;
			std::cout << "MUI-TEST PASS " << what << std::endl;
		} else {
			st.fail++;
			std::cout << "MUI-TEST FAIL " << what << " got " << got << std::endl;
		}
	}

	void finish_script() {
		State& st = state();
		if (st.done) {
			return;
		}
		st.done = true;
		std::cout << "MUI-TEST DONE " << st.pass << " pass " << st.fail << " fail" << std::endl;
	}

	std::string class_name(const void* obj, const std::type_info& ti) {
		static_cast<void>(obj);
		std::string name = ti.name();
#if defined(__GNUG__)
		int   status = 0;
		char* dem    = abi::__cxa_demangle(name.c_str(), nullptr, nullptr, &status);
		if (status == 0 && dem) {
			name = dem;
		}
		std::free(dem);
#endif
		return name;
	}

	SDL_Window* screen_window() {
		return Game_window::get_instance()->get_win()->get_screen_window();
	}

	// Layer pixel -> SDL window coordinates.
	bool layer_to_window(Mui_window* w, int lx, int ly, float& wx, float& wy) {
		int sx;
		int sy;
		if (!Game_window::get_instance()->get_win()->layer_to_screen(w->get_layer(), lx, ly, sx, sy)) {
			return false;
		}
		SDL_Renderer* r = SDL_GetRenderer(screen_window());
		return r && SDL_RenderCoordinatesToWindow(r, float(sx), float(sy), &wx, &wy);
	}

	// Point in a classic gump (relative to its origin) -> SDL window
	// coordinates, through its overlay layer when it has one.
	bool gump_to_window(const Gump* g, int dx, int dy, float& wx, float& wy) {
		Game_window* gwin = Game_window::get_instance();
		const int    gx   = g->get_x() + dx;
		const int    gy   = g->get_y() + dy;
		int          sx;
		int          sy;
		if (g->render_layer >= 0 && gwin->layer_is_visible(g->render_layer)) {
			if (!gwin->get_win()->layer_to_screen(g->render_layer, gx - g->layer_bounds.x, gy - g->layer_bounds.y, sx, sy)) {
				return false;
			}
		} else {
			gwin->get_win()->game_to_screen(gx, gy, false, sx, sy);
		}
		SDL_Renderer* r = SDL_GetRenderer(screen_window());
		return r && SDL_RenderCoordinatesToWindow(r, float(sx), float(sy), &wx, &wy);
	}

	// Live windows: the game clock and NPC positions the scripts compare across a wait.
	unsigned long& live_noted_clock() {
		static unsigned long noted = 0;
		return noted;
	}

	unsigned long live_clock_key() {
		const Game_clock* clk = Game_window::get_instance()->get_clock();
		return clk->get_total_minutes() * 1000000UL + static_cast<unsigned long>(clk->get_ticks());
	}

	std::map<int, Tile_coord>& live_noted_pos() {
		static std::map<int, Tile_coord> pos;
		return pos;
	}

	void push_click(float wx, float wy, Uint8 button) {
		const SDL_WindowID id = SDL_GetWindowID(screen_window());
		SDL_Event          e{};
		e.type             = SDL_EVENT_MOUSE_MOTION;
		e.motion.windowID  = id;
		e.motion.x         = wx;
		e.motion.y         = wy;
		e.motion.timestamp = SDL_GetTicksNS();
		SDL_PushEvent(&e);
		e                  = SDL_Event{};
		e.type             = SDL_EVENT_MOUSE_BUTTON_DOWN;
		e.button.windowID  = id;
		e.button.button    = button;
		e.button.down      = true;
		e.button.clicks    = 1;
		e.button.x         = wx;
		e.button.y         = wy;
		e.button.timestamp = SDL_GetTicksNS();
		SDL_PushEvent(&e);
		e.type        = SDL_EVENT_MOUSE_BUTTON_UP;
		e.button.down = false;
		SDL_PushEvent(&e);
	}

	// Press at one window point, move with the button held, release at the other.
	void push_drag(float x0, float y0, float x1, float y1) {
		const SDL_WindowID id = SDL_GetWindowID(screen_window());
		SDL_Event          e{};
		e.type             = SDL_EVENT_MOUSE_MOTION;
		e.motion.windowID  = id;
		e.motion.x         = x0;
		e.motion.y         = y0;
		e.motion.timestamp = SDL_GetTicksNS();
		SDL_PushEvent(&e);
		e                  = SDL_Event{};
		e.type             = SDL_EVENT_MOUSE_BUTTON_DOWN;
		e.button.windowID  = id;
		e.button.button    = SDL_BUTTON_LEFT;
		e.button.down      = true;
		e.button.clicks    = 1;
		e.button.x         = x0;
		e.button.y         = y0;
		e.button.timestamp = SDL_GetTicksNS();
		SDL_PushEvent(&e);
		e                  = SDL_Event{};
		e.type             = SDL_EVENT_MOUSE_MOTION;
		e.motion.windowID  = id;
		e.motion.state     = SDL_BUTTON_LMASK;
		e.motion.x         = x1;
		e.motion.y         = y1;
		e.motion.timestamp = SDL_GetTicksNS();
		SDL_PushEvent(&e);
		e                  = SDL_Event{};
		e.type             = SDL_EVENT_MOUSE_BUTTON_UP;
		e.button.windowID  = id;
		e.button.button    = SDL_BUTTON_LEFT;
		e.button.down      = false;
		e.button.x         = x1;
		e.button.y         = y1;
		e.button.timestamp = SDL_GetTicksNS();
		SDL_PushEvent(&e);
	}

	bool parse_key(const std::string& spec, SDL_Keycode& key, SDL_Keymod& mod) {
		mod = SDL_KMOD_NONE;
		if (spec.find("PAD_") != std::string::npos) {
			// A gamepad button as in a keys file: PAD_A, Shift-PAD_LB.
			ExultKey ek{SDLK_UNKNOWN, SDL_KMOD_NONE};
			if (!KeyBinder::ParseKeyToken(spec, ek)) {
				return false;
			}
			key = ek.key;
			mod = ek.mod;
			return true;
		}
		std::string name = spec;
		for (;;) {
			const auto plus = name.find('+');
			if (plus == std::string::npos || plus == 0) {
				break;
			}
			const std::string m = name.substr(0, plus);
			if (m == "shift") {
				mod = SDL_Keymod(mod | SDL_KMOD_LSHIFT);
			} else if (m == "ctrl") {
				mod = SDL_Keymod(mod | SDL_KMOD_LCTRL);
			} else if (m == "alt") {
				mod = SDL_Keymod(mod | SDL_KMOD_LALT);
			} else {
				break;
			}
			name = name.substr(plus + 1);
		}
		key = SDL_GetKeyFromName(name.c_str());
		return key != SDLK_UNKNOWN;
	}

	void push_key(SDL_Keycode key, SDL_Keymod mod) {
		SDL_Event e{};
		e.type          = SDL_EVENT_KEY_DOWN;
		e.key.windowID  = SDL_GetWindowID(screen_window());
		e.key.key       = key;
		e.key.scancode  = SDL_GetScancodeFromKey(key, nullptr);
		e.key.mod       = mod;
		e.key.down      = true;
		e.key.timestamp = SDL_GetTicksNS();
		SDL_PushEvent(&e);
		e.type     = SDL_EVENT_KEY_UP;
		e.key.down = false;
		SDL_PushEvent(&e);
	}

	// The command a key is bound to now, e.g. "quicksave" or
	// "create_item 952 -1 100"; "none" if unbound (a mod's key counts).
	std::string binding_of(const std::string& spec) {
		SDL_Keycode key;
		SDL_Keymod  mod;
		if (!keybinder || !parse_key(spec, key, mod)) {
			return "<bad key>";
		}
		SDL_Event e{};
		e.type    = SDL_EVENT_KEY_DOWN;
		e.key.key = key;
		e.key.mod = mod;
		ExultKey k{key, SDL_KMOD_NONE};
		KeyBinder::NormaliseEvent(e, k);
		for (const auto& b : keybinder->ListBindings()) {
			if (b.effective && b.key.key == k.key && b.key.mod == k.mod) {
				std::string out = b.action;
				int         n   = b.nparams;
				while (n > 0 && b.params[n - 1] == -1) {
					n--;
				}
				for (int i = 0; i < n; i++) {
					out += " " + std::to_string(b.params[i]);
				}
				return out;
			}
		}
		return "none";
	}

	std::string keys_file_path() {
		std::string path;
		config->value(("config/disk/game/" + Game::get_gametitle() + "/keys").c_str(), path, "(default)");
		return path;
	}

	// The user's live bindings as key = command lines, sorted.
	std::vector<std::string> flatten_bindings(const std::vector<KeyBinder::Binding>& all, bool user_only) {
		std::map<std::string, std::string> m;
		for (const auto& b : all) {
			if (user_only && b.source == KeyBinder::Source::patch) {
				continue;
			}
			std::string v = b.action;
			for (int i = 0; i < c_maxparams; i++) {
				v += " " + std::to_string(b.params[i]);
			}
			m[std::to_string(b.key.key) + "/" + std::to_string(unsigned(b.key.mod))] = v;
		}
		std::vector<std::string> out;
		for (const auto& kv : m) {
			out.push_back(kv.first + " " + kv.second);
		}
		return out;
	}

	int count_saves() {
		char mask[256];
		snprintf(mask, sizeof(mask), SAVENAME2, GAME_BG ? "bg" : GAME_SI ? "si" : "dev");
		FileList files;
		U7ListFiles(mask, files, true);
		return int(files.size());
	}

	bool cheat_flag(const std::string& which, bool& value) {
		if (which == "god") {
			value = cheat.in_god_mode();
		} else if (which == "wizard") {
			value = cheat.in_wizard_mode();
		} else if (which == "infravision") {
			value = cheat.in_infravision();
		} else if (which == "hackmover") {
			value = cheat.in_hack_mover();
		} else if (which == "eggs") {
			value = Game_window::get_instance()->paint_eggs;
		} else if (which == "pickpocket") {
			value = cheat.in_pickpocket();
		} else if (which == "grab") {
			value = cheat.grabbing_actor();
		} else if (which == "mapeditor") {
			value = cheat.in_map_editor();
		} else if (which == "tilegrid") {
			value = cheat.show_tile_grid();
		} else {
			return false;
		}
		return true;
	}

	// A file exists; a trailing '*' matches any name with that prefix.
	bool file_exists(const std::string& path) {
		if (path.empty() || path.back() != '*') {
			return U7exists(path);
		}
		FileList files;
		U7ListFiles(path, files, true);
		return !files.empty();
	}

	// A scratch window holding one Mui_tree, for tools/mui/tests/tree.mui.
	class Tree_demo_window : public Mui_window {
	public:
		Tree_demo_window() : Mui_window("Tree demo") {}

	protected:
		void build(Mui_box& body) override {
			std::vector<Mui_tree_node> nodes;
			Mui_tree_node              sound{"sound", "Sound", 3, true, {}};
			sound.children.push_back({"sound/music", "Music", 2, true, {}});
			sound.children.push_back({"sound/effects", "Effects", 1, true, {}});
			Mui_tree_node video{"video", "Video", 2, true, {}};
			Mui_tree_node fill{"video/fill", "Fill", 1, true, {}};
			fill.children.push_back({"video/fill/scaler", "Scaler", -1, true, {}});
			video.children.push_back({"video/window", "Window", 1, true, {}});
			video.children.push_back(fill);
			nodes.push_back(sound);
			nodes.push_back(video);
			nodes.push_back({"misc", "Misc", -1, true, {}});
			nodes.push_back({"off", "Switched off", -1, false, {}});
			auto* tree = body.add<Mui_tree>("demo.tree", nodes, [this](const std::string& node) {
				picked = node;
				if (auto* l = dynamic_cast<Mui_label*>(find("demo.picked"))) {
					l->text = node;
					l->invalidate();
				}
			});
			tree->state.parse(saved);
			tree->on_toggle = [this, tree] {
				saved = tree->state.serialise();
			};
			auto prev       = tree->on_select;
			tree->on_select = [this, tree, prev](const std::string& node) {
				saved = tree->state.serialise();
				prev(node);
			};
			body.add<Mui_label>(picked, Mui_font_role::body, Mui_colour::text)->id = "demo.picked";
		}

		void preferred_size(float& w, float& h) const override {
			w = 640;
			h = 480;
		}

	private:
		std::string saved;     // Tree state kept over rebuilds.
		std::string picked;    // Last selected node.
	};

	// A scratch settings window for tools/mui/tests/shell.mui: one toggle that
	// makes the window dirty, the standard Settings footer.
	class Shell_demo_window : public Mui_window {
	public:
		Shell_demo_window() : Mui_window("Shell demo") {}

		int applied = 0;

	protected:
		void build(Mui_box& body) override {
			body.add<Mui_toggle>("demo.toggle", changed, [this](bool v) {
				changed = v;
			});
			body.add<Mui_label>("Applied " + std::to_string(applied), Mui_font_role::body, Mui_colour::text)->id = "demo.applied";
		}

		void build_footer(Mui_box& footer) override {
			add_standard_buttons(footer, Footer_kind::settings);
		}

		void on_apply() override {
			applied++;
			changed = false;
			if (auto* l = dynamic_cast<Mui_label*>(find("demo.applied"))) {
				l->text = "Applied " + std::to_string(applied);
			}
			if (auto* t = dynamic_cast<Mui_toggle*>(find("demo.toggle"))) {
				t->value = false;
			}
		}

		void on_reset_page() override {
			resets++;
			changed = false;
			if (auto* t = dynamic_cast<Mui_toggle*>(find("demo.toggle"))) {
				t->value = false;
			}
		}

		bool has_changes() const override {
			return changed;
		}

		void preferred_size(float& w, float& h) const override {
			w = 560;
			h = 320;
		}

	private:
		bool changed = false;
		int  resets  = 0;
	};

	// Stored value of a config key, "<absent>" when it is not set.
	std::string config_text(const std::string& key) {
		if (!config->key_exists(key)) {
			return "<absent>";
		}
		std::string v;
		config->value(key, v, "");
		return v;
	}

	// Rows whose Apply opens a classic countdown or reloads the game text,
	// which the round trip cannot answer; they keep their own scripts.
	bool roundtrip_skips(Mui_options_model::Tab t, const Mui_options_model::Row& r) {
		using T = Mui_options_model::Tab;
		if (r.kind != Mui_options_model::Kind::choice || r.keys.empty()) {
			return true;
		}
		if (t == T::video) {
			return true;    // Every Video apply asks "Keep these settings?" (headless answers No).
		}
		if (t == T::ui) {
			return r.id == "menu_style" || r.id == "size" || r.id == "scale_method" || r.id == "fill_mode" || r.id == "fill_scaler"
				   || r.id == "palette" || r.id == "universal";
		}
		if (t == T::display) {
			// The preset row shows what the other rows add up to; expect-presets covers it.
			return r.id == "language" || r.id == "fonts" || r.id == "perf_preset";
		}
		return false;
	}

	// The settings manifest: every row of the six tables has exactly one entry in a group that exists, every preset value is
	// a choice of its row, and each preset matches itself. Returns the problems.
	std::vector<std::string> manifest_problems() {
		using M = Mui_options_model;
		std::vector<std::string> problems;
		std::set<std::string>    refs;
		std::set<std::string>    ids;
		for (const auto& n : Mui_manifest::nodes()) {
			if (!ids.insert(n.id).second) {
				problems.push_back(std::string("duplicate group ") + n.id);
			}
			if (*n.parent && !M::find_group(n.parent)) {
				problems.push_back(std::string("group ") + n.id + " has no parent " + n.parent);
			}
		}
		std::map<std::string, M::Row> rows;
		for (int t = 0; t < int(M::Tab::count); t++) {
			for (const auto& r : M::table_of(M::Tab(t))) {
				rows[std::string(M::tab_key(M::Tab(t))) + "/" + r.id] = r;
			}
		}
		for (const auto& e : Mui_manifest::entries()) {
			if (!refs.insert(e.ref).second) {
				problems.push_back(std::string("duplicate entry ") + e.ref);
			}
			if (!ids.count(e.group)) {
				problems.push_back(std::string(e.ref) + " is in the unknown group " + e.group);
			}
			const auto it = rows.find(e.ref);
			if (it == rows.end()) {
				// A mod's row (mod_sounds, crossfade, positional) only exists when the mod provides it.
				if (!Mui_manifest::is_optional_row(e.ref)) {
					problems.push_back(std::string("entry ") + e.ref + " has no row");
				}
				continue;
			}
			if (e.preset.empty()) {
				continue;
			}
			if (e.preset.size() != size_t(Mui_manifest::preset_count)) {
				problems.push_back(std::string(e.ref) + " has " + std::to_string(e.preset.size()) + " preset values");
				continue;
			}
			if (it->second.config_values.empty()) {
				problems.push_back(std::string(e.ref) + " has preset values but is not a config row");
				continue;
			}
			for (const char* v : e.preset) {
				const auto& cv = it->second.config_values;
				if (std::find(cv.begin(), cv.end(), std::string(v)) == cv.end()) {
					problems.push_back(std::string(e.ref) + " preset value " + v + " is not one of its choices");
				}
			}
		}
		for (const auto& kv : rows) {
			if (!refs.count(kv.first) && !Mui_manifest::is_optional_row(kv.first)) {
				problems.push_back("row " + kv.first + " has no manifest entry");
			}
		}
		for (int p = 0; p < Mui_manifest::preset_count; p++) {
			const int got = Mui_manifest::match_preset([p](const std::string& ref) {
				const auto* e = Mui_manifest::find(ref);
				return e && !e->preset.empty() ? std::string(e->preset[size_t(p)]) : std::string();
			});
			if (got != p) {
				problems.push_back(
						std::string("preset ") + Mui_manifest::preset_name(p) + " matches as " + Mui_manifest::preset_name(got));
			}
		}
		// Presets are ordered: no effect is on in a lower preset and off in a higher one.
		for (const auto& e : Mui_manifest::entries()) {
			if (e.preset.size() == size_t(Mui_manifest::preset_count)) {
				for (int p = 1; p < Mui_manifest::preset_count; p++) {
					if (std::string(e.preset[size_t(p - 1)]) == "yes" && std::string(e.preset[size_t(p)]) == "no") {
						problems.push_back(std::string(e.ref) + " is on in a lower preset than it is off");
					}
				}
			}
		}
		// The suggestion follows the machine; the signature ignores a few pixels of window size.
		Mui_manifest::Machine m;
		m.cores = 2;
		if (Mui_manifest::suggest_preset(m) != Mui_manifest::preset_low) {
			problems.emplace_back("2 cores should suggest low");
		}
		m.cores = 8;
		if (Mui_manifest::suggest_preset(m) != Mui_manifest::preset_high) {
			problems.emplace_back("8 cores without a GPU should suggest high");
		}
		m.accelerated = true;
		if (Mui_manifest::suggest_preset(m) != Mui_manifest::preset_ultra) {
			problems.emplace_back("8 cores with a GPU should suggest ultra");
		}
		m.cores = 4;
		if (Mui_manifest::suggest_preset(m) != Mui_manifest::preset_high) {
			problems.emplace_back("4 cores with a GPU should suggest high");
		}
		m.width                 = 1000;
		m.height                = 700;
		Mui_manifest::Machine n = m;
		n.width                 = 1010;
		if (Mui_manifest::signature(m) != Mui_manifest::signature(n)) {
			problems.emplace_back("a few pixels of window size changed the signature");
		}
		n.cores = 8;
		if (Mui_manifest::signature(m) == Mui_manifest::signature(n)) {
			problems.emplace_back("a change of cores kept the signature");
		}
		return problems;
	}

	// Presets through the Display model: choosing one sets its rows and shows it, changing one of the rows shows Custom,
	// and nothing is written before Apply. Leaves the config as it found it.
	std::vector<std::string> preset_problems() {
		using M = Mui_options_model;
		std::vector<std::string> problems;
		std::string              before;
		config->value("config/video/perf_preset", before, "<absent>");
		M    model(M::Tab::display);
		auto value_of = [&model](const std::string& id) {
			const auto* r = model.find(id);
			return r && r->value >= 0 && r->value < int(r->config_values.size()) ? r->config_values[size_t(r->value)]
																				 : std::string("?");
		};
		for (int p = 0; p < Mui_manifest::preset_count; p++) {
			const auto* row = model.find("perf_preset");
			if (!row) {
				return {"no perf_preset row"};
			}
			model.set_value("perf_preset", p);
			if (value_of("perf_preset") != Mui_manifest::preset_name(p)) {
				problems.push_back(std::string("choosing ") + Mui_manifest::preset_name(p) + " shows " + value_of("perf_preset"));
			}
			for (const auto& e : Mui_manifest::entries()) {
				const std::string ref = e.ref;
				if (e.preset.empty() || ref.compare(0, 8, "display/") != 0) {
					continue;
				}
				if (value_of(ref.substr(8)) != e.preset[size_t(p)]) {
					problems.push_back(ref + " is " + value_of(ref.substr(8)) + " under " + Mui_manifest::preset_name(p));
				}
			}
			// One switch off the preset: Custom (a toggle that is the same in the next preset can leave it).
			const auto* light = model.find("shaded_light");
			if (light) {
				model.set_value("shaded_light", light->value == 0 ? 1 : 0);
			}
			if (value_of("perf_preset") != Mui_manifest::preset_name(Mui_manifest::match_preset([&](const std::string& ref) {
					return ref.compare(0, 8, "display/") == 0 ? value_of(ref.substr(8)) : std::string();
				}))) {
				problems.emplace_back("the preset row does not follow the rows");
			}
		}
		// Nothing is written until Apply: the key is as it was.
		std::string after;
		config->value("config/video/perf_preset", after, "<absent>");
		if (after != before) {
			problems.push_back("the preset key changed before Apply: " + before + " -> " + after);
		}
		return problems;
	}

	// Change every row of the six pages through its model, apply, read the
	// value back from a fresh model, restore it, apply, and check the keys.
	void options_roundtrip(std::vector<std::string>& problems, int& tested, int& skipped) {
		using M = Mui_options_model;
		for (int ti = 0; ti < int(M::Tab::count); ti++) {
			const auto               t   = M::Tab(ti);
			const std::string        tab = M::tab_key(t);
			std::vector<std::string> ids;
			{
				M probe(t);
				for (const auto& r : probe.rows()) {
					if (!r.visible) {
						continue;
					}
					if (roundtrip_skips(t, r)) {
						skipped++;
						std::cout << "MUI-TEST info roundtrip skip " << tab << "/" << r.id << '\n' << std::flush;
					} else {
						ids.push_back(r.id);
					}
				}
			}
			for (const auto& id : ids) {
				std::map<std::string, std::string> before;
				int                                orig = -1;
				int                                want = -1;
				{
					M           m(t);
					const auto* r = m.find(id);
					if (!r || !r->visible || r->choices.size() < 2) {
						continue;    // Hidden by a change to another row.
					}
					std::istringstream keys(r->keys);
					for (std::string k; keys >> k;) {
						before[k] = config_text(k);
					}
					orig = r->value;
					want = orig == int(r->choices.size()) - 1 ? 0 : int(r->choices.size()) - 1;
					m.set_value(id, want);
					m.apply();
				}
				tested++;
				int got = -1;
				{
					M           m(t);
					const auto* r = m.find(id);
					got           = r ? r->value : -2;
					if (got != want) {
						problems.push_back(tab);
						problems.back() += "/" + id + " read back " + std::to_string(got) + " not " + std::to_string(want);
					}
					if (r && orig >= 0) {
						m.set_value(id, orig);
						m.apply();
					}
				}
				M           m(t);
				const auto* r = m.find(id);
				if (!r || r->value != orig) {
					problems.push_back(tab);
					problems.back()
							+= "/" + id + " restored to " + std::to_string(r ? r->value : -2) + " not " + std::to_string(orig);
				}
				for (const auto& kv : before) {
					const std::string now = config_text(kv.first);
					// A key that was missing may now hold the value that was in effect.
					if (now != kv.second && kv.second != "<absent>") {
						problems.push_back(kv.first + " = " + now + " not " + kv.second);
					}
				}
			}
		}
	}

	// The frame of the window a frame-metrics command names: the themed
	// window on top (no target), else a gump (Inv_test::gump_of).
	bool target_frame(Mui_window* win, const std::string& spec, Mui_frame_rects& out, std::string& why) {
		Game_window* gwin = Game_window::get_instance();
		if (spec.empty() || spec == "window") {
			if (!win) {
				why = "no themed window";
				return false;
			}
			win->force_paint();
			if (!win->frame_metrics(out)) {
				why = "not laid out";
				return false;
			}
			return true;
		}
		if (spec == "conversation") {
			Mui_dialogue* v = Mui_dialogue_test::view();
			if (!v || !v->frame_metrics(out)) {
				why = "no themed conversation";
				return false;
			}
			return true;
		}
		Gump* g = Inv_test::gump_of(spec);
		if (!g) {
			why = "no gump " + spec;
			return false;
		}
		gwin->set_all_dirty();
		gwin->paint();
		if (!g->frame_metrics(out)) {
			why = spec + " has no standard frame";
			return false;
		}
		return true;
	}

	// The numbers of a frame, relative to the window's top right corner.
	std::string frame_text(const Mui_frame_rects& f) {
		const TileRect& w = f.frame;
		std::string     s = "size " + std::to_string(w.w) + "x" + std::to_string(w.h) + " title_h " + std::to_string(f.title.h)
						+ " title_top " + std::to_string(f.title.y - w.y) + " x " + std::to_string(f.close.w) + "x"
						+ std::to_string(f.close.h) + " x_right " + std::to_string(w.x + w.w - (f.close.x + f.close.w)) + " x_top "
						+ std::to_string(f.close.y - w.y);
		if (f.search.w > 0) {
			s += " search " + std::to_string(f.search.w) + "x" + std::to_string(f.search.h) + " search_gap "
				 + std::to_string(f.close.x - (f.search.x + f.search.w)) + " search_top " + std::to_string(f.search.y - w.y);
		} else {
			s += " search none";
		}
		if (f.filters.w > 0) {
			s += " filter_x " + std::to_string(f.filters.x - w.x) + " filter_below_title "
				 + std::to_string(f.filters.y - (f.title.y + f.title.h));
		}
		return s;
	}

	// Where two frames differ (title bar, X, search box), or "" if they match.
	std::string frame_diff(const Mui_frame_rects& a, const Mui_frame_rects& b, bool filters) {
		std::string out;
		auto        cmp = [&out](const char* what, int x, int y) {
            if (x != y) {
                out += std::string(out.empty() ? "" : ", ") + what + " " + std::to_string(x) + " vs " + std::to_string(y);
            }
		};
		cmp("title_h", a.title.h, b.title.h);
		cmp("title_top", a.title.y - a.frame.y, b.title.y - b.frame.y);
		cmp("x_w", a.close.w, b.close.w);
		cmp("x_h", a.close.h, b.close.h);
		cmp("x_right", a.frame.x + a.frame.w - a.close.x - a.close.w, b.frame.x + b.frame.w - b.close.x - b.close.w);
		cmp("x_top", a.close.y - a.frame.y, b.close.y - b.frame.y);
		cmp("text_left", a.text.x - a.frame.x, b.text.x - b.frame.x);
		if (a.search.w > 0 && b.search.w > 0) {
			cmp("search_w", a.search.w, b.search.w);
			cmp("search_h", a.search.h, b.search.h);
			cmp("search_gap", a.close.x - a.search.x - a.search.w, b.close.x - b.search.x - b.search.w);
			cmp("search_top", a.search.y - a.frame.y, b.search.y - b.frame.y);
		}
		if (filters && a.filters.w > 0 && b.filters.w > 0) {
			cmp("filter_x", a.filters.x - a.frame.x, b.filters.x - b.frame.x);
			cmp("filter_below_title", a.filters.y - a.title.y - a.title.h, b.filters.y - b.title.y - b.title.h);
		}
		return out;
	}

	Mui_tree* find_tree(Mui_window* win, const std::string& id) {
		return win ? dynamic_cast<Mui_tree*>(win->find(id)) : nullptr;
	}

	// How often a node id appears in a tree, and how many leaves it has.
	int count_nodes(const std::vector<Mui_tree_node>& nodes, const std::string& id, int& leaves) {
		int n = 0;
		for (const auto& node : nodes) {
			n += node.id == id ? 1 : 0;
			if (node.children.empty()) {
				leaves++;
			}
			n += count_nodes(node.children, id, leaves);
		}
		return n;
	}

	void open_target(const std::string& what, const std::string& arg) {
		State& st   = state();
		st.log_open = true;
		auto* gman  = Game_window::get_instance()->get_gump_man();
		if (what == "menu") {
			ActionMenuGump(nullptr);
		} else if (what == "shell-demo") {
			Shell_demo_window demo;
			gman->do_modal_gump(&demo, Mouse::hand);
		} else if (what == "tree-demo") {
			Tree_demo_window demo;
			gman->do_modal_gump(&demo, Mouse::hand);
		} else if (what == "journey") {
			// open journey [save|load]: Save / Load, or opened only to save or to load.
			bool restored = false;
			if (Mui::open_journey_log(&restored, arg == "save" ? 1 : arg == "load" ? 2 : 0)) {
				st.restored = restored;
				std::cout << "MUI-TEST info journey closed, restored " << (restored ? "yes" : "no") << std::endl;
			} else {
				ActionFileGump(nullptr);
			}
		} else if (what == "worldmap") {
			if (!Mui::open_world_map()) {
				st.log_open = false;
				expect(false, "open worldmap", "not available (world map off)");
			}
		} else if (what == "quests") {
			if (!Mui::open_quest_journal()) {
				st.log_open = false;
				expect(false, "open quests", "not available (classic style)");
			}
		} else if (what == "options") {
			if (!Mui::open_options(arg.empty() ? nullptr : arg.c_str())) {
				Gamemenu_gump menu;
				gman->do_modal_gump(&menu, Mouse::hand);
			}
		} else if (what == "classic-display") {
			// The classic Game Display options gump, whatever the style.
			GameDisplayOptions_gump display;
			gman->do_modal_gump(&display, Mouse::hand);
		} else if (what == "classic-video") {
			// The classic Video Options gump, whatever the style.
			VideoOptions_gump video;
			gman->do_modal_gump(&video, Mouse::hand);
		} else if (what == "cheats" || what == "classic-cheats") {
			// The classic cheat screen has its own loop the driver cannot
			// reach: queue Escape so it closes straight away.
			if (what == "classic-cheats" || !Mui::themed("cheats")) {
				push_key(SDLK_ESCAPE, SDL_KMOD_NONE);
				st.log_open    = false;
				st.last_opened = "CheatScreen";
				std::cout << "MUI-TEST info opened CheatScreen" << std::endl;
			}
			cheat.cheat_screen();
		} else if (what == "doctor") {
			// The cheat window on a game doctor section, in any style.
			if (!Mui::open_doctor(arg.empty() ? "doctor_checkup" : arg.c_str())) {
				st.log_open = false;
				expect(false, "open doctor " + arg, "not available (cheats off?)");
			}
		} else if (what == "classic-menu") {
			Gamemenu_gump menu;
			gman->do_modal_gump(&menu, Mouse::hand);
		} else if (what == "classic-file") {
			auto* g = new Newfile_gump();
			gman->do_modal_gump(g, Mouse::hand);
			delete g;
		} else {
			st.log_open = false;
			expect(false, "open " + what, "unknown target");
		}
		st.log_open = false;
	}

	void run_command(Mui_window* win, Modal_gump* gump) {
		State& st = state();
		if (st.mod_set) {
			SDL_SetModState(SDL_KMOD_NONE);
			st.mod_set = false;
		}
		const std::string  line = st.lines[st.pc++];
		std::istringstream ss(line);
		std::string        cmd;
		ss >> cmd;
		std::string rest;
		std::getline(ss, rest);
		const auto b = rest.find_first_not_of(' ');
		rest         = b == std::string::npos ? std::string() : rest.substr(b);
		if (cmd == "ui-hold" && Ui_frame_timing::hold(rest)) {
			--st.pc;    // Run again next frame, silently: an echo would be timed as part of the frame.
			return;
		}
		std::istringstream args(rest);
		std::cout << "MUI-TEST info > " << line << std::endl;
		Game_window* gwin = Game_window::get_instance();
		// MSVC stops at 128 nested blocks, which one else-if chain of every command passes: a second chain carries on.
		bool more_commands = false;
		// The second chain also grew past the limit: a third carries on.
		bool more_commands_2 = false;
		// The second chain grew past the limit again: it is split in two.
		bool more_commands_3 = false;
		if (Mui_dialogue_test::run(cmd, rest)) {
		} else if (Mui_book_window::run_command(cmd, rest, win)) {
		} else if (Inv_test::run(cmd, rest)) {
		} else if (Custom_bar::run_command(cmd, rest)) {
		} else if (Mui_world_map_window::run_command(cmd, rest, win)) {
		} else if (Ui_frame_timing::run_command(cmd, rest)) {
		} else if (cmd == "wait") {
			int ms = 0;
			args >> ms;
			st.next_time = SDL_GetTicks() + uint32(std::max(0, ms));
		} else if (cmd == "style") {
			if (rest == "none") {
				config->remove("config/gameplay/menu_style", true);
			} else if (win) {
				win->switch_theme(rest);
			} else {
				config->set("config/gameplay/menu_style", rest, true);
				Custom_bar::sync();
			}
		} else if (cmd == "display") {
			int w = 0;
			int h = 0;
			args >> w >> h;
			Image_window* iw = gwin->get_win();
			gwin->resized(
					unsigned(w), unsigned(h), false, unsigned(iw->get_game_width()), unsigned(iw->get_game_height()),
					unsigned(iw->get_scale_factor()), unsigned(iw->get_scaler()), iw->get_fill_mode(),
					unsigned(iw->get_fill_scaler()));
			gwin->set_all_dirty();
		} else if (cmd == "open") {
			std::string what;
			std::string arg;
			args >> what >> arg;
			open_target(what, arg);
		} else if (cmd == "click") {
			TileRect r;
			if (!win || !win->widget_rect(rest, r)) {
				expect(false, "click " + rest, win ? "no such widget" : "no themed window");
			} else {
				win->force_paint();    // Layout must be current.
				win->widget_rect(rest, r);
				float wx;
				float wy;
				if (layer_to_window(win, r.x + r.w / 2, r.y + r.h / 2, wx, wy)) {
					push_click(wx, wy, SDL_BUTTON_LEFT);
				} else {
					expect(false, "click " + rest, "unmappable");
				}
			}
		} else if (cmd == "swipe" || cmd == "wheel") {
			// swipe ID DX DY: a trackpad two-finger swipe (fractional wheel events, as SDL reports one) over the
			// middle of a widget, in notches (DY > 0 up, DX > 0 right). wheel ID DY: one mouse wheel notch.
			std::string id;
			float       dx = 0;
			float       dy = 0;
			args >> id >> dx;
			if (cmd == "swipe") {
				args >> dy;
			}
			TileRect r;
			float    wx;
			float    wy;
			if (!win || !win->widget_rect(id, r)) {
				expect(false, cmd + " " + rest, win ? "no such widget" : "no themed window");
			} else if (!layer_to_window(win, r.x + r.w / 2, r.y + r.h / 2, wx, wy)) {
				expect(false, cmd + " " + rest, "unmappable");
			} else if (cmd == "swipe") {
				Mui_selftest::swipe_window(wx, wy, dx, dy);
			} else {
				Mui_selftest::wheel_window(wx, wy, int(dx));
			}
		} else if (cmd == "scroll-mark" || cmd == "expect-scroll") {
			// scroll-mark ID: note a scroll view's or list's offset. expect-scroll ID down|up|same: how it moved since.
			static std::map<std::string, int> marks;
			std::string                       id;
			std::string                       want;
			args >> id >> want;
			Mui_widget* w   = win ? win->find(id) : nullptr;
			int         pos = 0;
			if (auto* sv = dynamic_cast<Mui_scroll_view*>(w)) {
				pos = sv->scroll;
			} else if (auto* li = dynamic_cast<Mui_list*>(w)) {
				pos = li->scroll;
			} else {
				w = nullptr;
			}
			if (!w) {
				expect(false, cmd + " " + rest, "no scroll view or list");
			} else if (cmd == "scroll-mark") {
				marks[id] = pos;
				std::cout << "MUI-TEST info scroll " << id << " " << pos << std::endl;
			} else {
				const int         d   = pos - marks[id];
				const std::string got = d > 0 ? "down" : d < 0 ? "up" : "same";
				expect(got == want, cmd + " " + rest, got + " (" + std::to_string(pos) + ")");
			}
		} else if (cmd == "rclick") {
			// Right-click at a layer point (outside the window closes it).
			int x = 0;
			int y = 0;
			args >> x >> y;
			float wx;
			float wy;
			if (win && layer_to_window(win, x, y, wx, wy)) {
				push_click(wx, wy, SDL_BUTTON_RIGHT);
			}
		} else if (cmd == "gclick") {
			// Click in the classic modal gump on top: X Y from its origin,
			// optionally "right".
			int         x = 0;
			int         y = 0;
			std::string which;
			args >> x >> y >> which;
			float wx;
			float wy;
			if (win || !gump) {
				expect(false, "gclick " + rest, win ? "a themed window is on top" : "no classic gump");
			} else if (gump_to_window(gump, x, y, wx, wy)) {
				push_click(wx, wy, which == "right" ? SDL_BUTTON_RIGHT : SDL_BUTTON_LEFT);
			} else {
				expect(false, "gclick " + rest, "unmappable");
			}
		} else if (cmd == "expect-gump") {
			// Class of the classic modal gump on top, or "none".
			const std::string got = win ? "<themed window>" : gump ? class_name(gump, typeid(*gump)) : "none";
			const bool        ok  = rest == "none" ? got == "none" : got.find(rest) != std::string::npos;
			expect(ok, "gump " + rest, got);
		} else if (cmd == "key") {
			SDL_Keycode key;
			SDL_Keymod  mod;
			if (parse_key(rest, key, mod)) {
				if (mod != SDL_KMOD_NONE) {
					SDL_SetModState(mod);
					st.mod_set = true;
				}
				push_key(key, mod);
			} else {
				expect(false, "key " + rest, "unknown key");
			}
		} else if (cmd == "type") {
			// "..." keeps leading and trailing spaces.
			std::string text = rest;
			if (text.size() >= 2 && text.front() == '"' && text.back() == '"') {
				text = text.substr(1, text.size() - 2);
			}
			if (win) {
				win->text_input(text.c_str());
			}
		} else if (cmd == "select") {
			std::string id;
			int         idx = 0;
			args >> id >> idx;
			Mui_widget* w = win ? win->find(id) : nullptr;
			if (!w || !w->select_index(idx)) {
				expect(false, "select " + rest, "no such widget");
			}
		} else if (cmd == "pause-world") {
			// pause-world on|off: hold the world's clock (schedules, a passer-by who comes to
			// talk) so a long script of windows is not interrupted by the game.
			if (rest == "on") {
				gwin->get_tqueue()->pause(SDL_GetTicks());
			} else if (gwin->get_tqueue()->is_paused()) {
				gwin->get_tqueue()->resume(SDL_GetTicks());
			}
		} else if (cmd == "pause-gumps") {
			// pause-gumps on|off: the "Pause while windows are open" option (config gumps_dont_pause_game),
			// applied now. "set-config" only writes the key.
			gwin->get_gump_man()->set_gumps_dont_pause_game(rest == "off");
		} else if (cmd == "note-clock") {
			// note-clock: remember the game clock; expect-clock-advanced / expect-clock-still compare.
			live_noted_clock() = live_clock_key();
		} else if (cmd == "expect-clock-advanced" || cmd == "expect-clock-still") {
			const unsigned long now = live_clock_key();
			const bool          adv = now != live_noted_clock();
			expect(adv == (cmd == "expect-clock-advanced"), cmd, adv ? "advanced" : "still");
		} else if (cmd == "note-npc-pos") {
			// note-npc-pos N: remember where NPC N stands (0 is the Avatar).
			int num = -1;
			args >> num;
			const Actor* npc = gwin->get_npc(num);
			if (!npc) {
				expect(false, "note-npc-pos " + rest, "<missing>");
			} else {
				live_noted_pos()[num] = npc->get_tile();
			}
		} else if (cmd == "expect-npc-moved" || cmd == "expect-npc-still") {
			int num = -1;
			args >> num;
			const Actor* npc = gwin->get_npc(num);
			auto         it  = live_noted_pos().find(num);
			if (!npc || it == live_noted_pos().end()) {
				expect(false, cmd + " " + rest, npc ? "no note-npc-pos" : "<missing>");
			} else {
				const Tile_coord now   = npc->get_tile();
				const bool       moved = now.tx != it->second.tx || now.ty != it->second.ty;
				expect(moved == (cmd == "expect-npc-moved"), cmd + " " + rest, moved ? "moved" : "still");
			}
		} else if (cmd == "expect-live-windows") {
			// expect-live-windows N: themed windows open as non-modal panels over the running game.
			int want = 0;
			args >> want;
			expect(int(Mui_window::live_windows().size()) == want, "live windows " + rest,
				   std::to_string(Mui_window::live_windows().size()));
		} else if (cmd == "close-live") {
			// close-live: close every live window (none open is fine).
			for (Mui_window* w : Mui_window::live_windows()) {
				w->finish();
			}
		} else if (cmd == "expect-live-takes") {
			// expect-live-takes X Y yes|no: a click at this game point lands on the live window (yes) or
			// goes to the game (no).
			int         x = 0;
			int         y = 0;
			std::string want;
			args >> x >> y >> want;
			int sx;
			int sy;
			gwin->get_win()->game_to_screen(x, y, false, sx, sy);
			bool takes = false;
			for (Mui_window* w : Mui_window::live_windows()) {
				takes = takes || w->live_hit(sx, sy);
			}
			expect(takes == (want == "yes"), "live takes " + rest, takes ? "window" : "game");
		} else if (cmd == "npc-walk") {
			// npc-walk N DX DY: send NPC N walking DX, DY tiles from where it stands (a test helper).
			int num = -1;
			int dx  = 0;
			int dy  = 0;
			args >> num >> dx >> dy;
			Actor* npc = gwin->get_npc(num);
			if (!npc || !npc->walk_path_to_tile(npc->get_tile() + Tile_coord(dx, dy, 0), gwin->get_std_delay(), 0, 1)) {
				expect(false, "npc-walk " + rest, npc ? "no path" : "<missing>");
			}
		} else if (cmd == "player-walk") {
			// player-walk DX DY: the player's walk (as with the right mouse button held), one go, toward
			// DX, DY (each -1, 0 or 1) from the Avatar; it walks the step distance and the party follows
			// through Party_manager. "player-stop" stops it. (npc-walk is a script's walk, which the party
			// does not follow.)
			int dx = 0;
			int dy = 0;
			args >> dx >> dy;
			int ax = 0;
			int ay = 0;
			gwin->get_shape_location(gwin->get_main_actor(), ax, ay);
			gwin->start_actor(ax + dx * 64, ay + dy * 64, Mouse::mouse()->avatar_speed);
		} else if (cmd == "player-stop") {
			gwin->stop_actor();
		} else if (cmd == "party-add" || cmd == "party-remove") {
			// party-add N: put NPC N in the party, following, beside the Avatar. party-remove N: take it out
			// (a test helper for the party formation scenario).
			int num = -1;
			args >> num;
			Actor* npc = gwin->get_npc(num);
			Actor* av  = gwin->get_main_actor();
			if (!npc || !av) {
				expect(false, cmd + " " + rest, "<missing>");
			} else if (cmd == "party-add") {
				const Tile_coord spot = Map_chunk::find_spot(av->get_tile(), 3, npc);
				if (spot.tx >= 0) {
					npc->move(spot);
				}
				npc->set_schedule_type(Schedule::follow_avatar);
				expect(gwin->get_party_man()->add_to_party(npc) || npc->is_in_party(), cmd + " " + rest, "party full?");
			} else {
				expect(gwin->get_party_man()->remove_from_party(npc), cmd + " " + rest, "not in party");
			}
		} else if (cmd == "party-order") {
			// party-order FROM TO: move the member at place FROM to place TO (0 is the first follower).
			int from = -1;
			int to   = -1;
			args >> from >> to;
			expect(gwin->get_party_man()->move_member(from, to), "party-order " + rest, "nothing moved");
		} else if (cmd == "party-hold") {
			// party-hold on|off: the Y key's hold and follow, through the same code.
			Party_set_hold(rest == "on");
		} else if (cmd == "expect-party-order") {
			// expect-party-order N...: the party's members, first follower first, are exactly these NPCs.
			std::vector<int> want;
			int              n = 0;
			while (args >> n) {
				want.push_back(n);
			}
			std::string got;
			bool        same = int(want.size()) == gwin->get_party_man()->get_count();
			for (int i = 0; i < gwin->get_party_man()->get_count(); ++i) {
				got += std::to_string(gwin->get_party_man()->get_member(i)) + " ";
				same = same && i < int(want.size()) && gwin->get_party_man()->get_member(i) == want[i];
			}
			expect(same, "party order " + rest, got);
		} else if (cmd == "expect-npc-in-party") {
			// expect-npc-in-party N yes|no
			int         num = -1;
			std::string want;
			args >> num >> want;
			const Actor* npc = gwin->get_npc(num);
			expect(npc && npc->is_in_party() == (want == "yes"), cmd + " " + rest, npc ? "other" : "<missing>");
		} else if (cmd == "set-npc-schedule" || (cmd == "expect-npc-schedule" && rest.find("current") == std::string::npos)) {
			// set-npc-schedule N NAME / expect-npc-schedule N NAME (NAME may start with ! to mean "not"):
			// NAME is wait, follow_avatar, combat, loiter or stand.
			int         num = -1;
			std::string name;
			args >> num >> name;
			const bool negate = !name.empty() && name[0] == '!';
			if (negate) {
				name.erase(0, 1);
			}
			int sched = -1;
			if (name == "wait") {
				sched = Schedule::wait;
			} else if (name == "follow_avatar") {
				sched = Schedule::follow_avatar;
			} else if (name == "combat") {
				sched = Schedule::combat;
			} else if (name == "loiter") {
				sched = Schedule::loiter;
			} else if (name == "stand") {
				sched = Schedule::stand;
			}
			Actor* npc = gwin->get_npc(num);
			if (!npc || sched < 0) {
				expect(false, cmd + " " + rest, npc ? "unknown schedule" : "<missing>");
			} else if (cmd == "set-npc-schedule") {
				npc->set_schedule_type(sched);
			} else {
				expect((npc->get_schedule_type() == sched) != negate, cmd + " " + rest, std::to_string(npc->get_schedule_type()));
			}
		} else if (cmd == "log-party") {
			// log-party FILE: append one line with the tiles of the Avatar and each party member (in party
			// order), for comparing two binaries' party walks.
			std::ofstream out(rest, std::ios::app);
			const Actor*  av = gwin->get_main_actor();
			if (!out || !av) {
				expect(false, "log-party " + rest, "cannot write");
			} else {
				out << "0:" << av->get_tile().tx << ',' << av->get_tile().ty;
				for (int i = 0; i < gwin->get_party_man()->get_count(); ++i) {
					const Actor* npc = gwin->get_npc(gwin->get_party_man()->get_member(i));
					out << ' ' << gwin->get_party_man()->get_member(i) << ':';
					if (npc) {
						out << npc->get_tile().tx << ',' << npc->get_tile().ty;
					} else {
						out << '?';
					}
				}
				out << '\n';
			}
		} else if (cmd == "game-click" || cmd == "game-press" || cmd == "game-release") {
			// game-click|game-press|game-release X Y [right]: click, press or release a mouse button on the
			// game picture at a game coordinate (a live window there takes it first, as in play). A press
			// and a later release hold the button down across a wait (a right press walks the Avatar).
			int         x = 0;
			int         y = 0;
			std::string which;
			args >> x >> y >> which;
			int sx;
			int sy;
			gwin->get_win()->game_to_screen(x, y, false, sx, sy);
			float         wx = 0;
			float         wy = 0;
			SDL_Renderer* r  = SDL_GetRenderer(screen_window());
			const Uint8   b  = which == "right" ? SDL_BUTTON_RIGHT : SDL_BUTTON_LEFT;
			if (!r || !SDL_RenderCoordinatesToWindow(r, float(sx), float(sy), &wx, &wy)) {
				expect(false, cmd + " " + rest, "unmappable");
			} else if (cmd == "game-click") {
				push_click(wx, wy, b);
			} else {
				SDL_Event e{};
				e.type             = cmd == "game-press" ? SDL_EVENT_MOUSE_BUTTON_DOWN : SDL_EVENT_MOUSE_BUTTON_UP;
				e.button.windowID  = SDL_GetWindowID(screen_window());
				e.button.button    = b;
				e.button.down      = cmd == "game-press";
				e.button.clicks    = 1;
				e.button.x         = wx;
				e.button.y         = wy;
				e.button.timestamp = SDL_GetTicksNS();
				SDL_PushEvent(&e);
			}
		} else if (cmd == "select-other") {
			// select-other ID: choose another value than the current one (the first, else the second).
			Mui_widget* w = win ? win->find(rest) : nullptr;
			if (!w) {
				expect(false, "select-other " + rest, "no such widget");
			} else {
				const std::string before = w->value_text();
				if (!w->select_index(0) || w->value_text() == before) {
					w->select_index(1);
				}
				std::cout << "MUI-TEST info select-other " << rest << ": " << before << " -> " << w->value_text() << std::endl;
			}
		} else if (cmd == "note-widget") {
			Mui_widget* w  = win ? win->find(rest) : nullptr;
			st.noted[rest] = w ? w->value_text() : std::string("<missing>");
			std::cout << "MUI-TEST info noted " << rest << " = " << st.noted[rest] << std::endl;
		} else if (cmd == "expect-widget-noted" || cmd == "expect-widget-not-noted") {
			// The widget's value is (or is not) the one note-widget kept.
			Mui_widget*       w    = win ? win->find(rest) : nullptr;
			const std::string now  = w ? w->value_text() : std::string("<missing>");
			const bool        same = now == st.noted[rest];
			expect(same == (cmd == "expect-widget-noted"), cmd.substr(7) + " " + rest + " (" + st.noted[rest] + ")", now);
		} else if (cmd == "expect-widget-starts") {
			// expect-widget-starts ID TEXT: the widget's value begins with TEXT.
			std::string id;
			std::string want;
			args >> id;
			std::getline(args, want);
			const auto wb = want.find_first_not_of(' ');
			want          = wb == std::string::npos ? std::string() : want.substr(wb);
			Mui_widget* w = win ? win->find(id) : nullptr;
			expect(w && w->value_text().compare(0, want.size(), want) == 0, "widget " + id + " starts " + want,
				   w ? w->value_text() : "<missing>");
		} else if (cmd == "expect-tree-leaves") {
			// expect-tree-leaves TREE KEY...: each key is a node of the tree exactly once, and the
			// tree has no other leaf (nothing lost, nothing twice).
			std::string tid;
			args >> tid;
			Mui_tree*   t = find_tree(win, tid);
			std::string key;
			int         want = 0;
			std::string bad;
			while (t && args >> key) {
				int leaves = 0;
				want++;
				if (count_nodes(t->get_nodes(), key, leaves) != 1) {
					bad += " " + key;
				}
			}
			int leaves = 0;
			if (t) {
				count_nodes(t->get_nodes(), std::string(), leaves);
			}
			if (t && leaves != want) {
				bad += " (" + std::to_string(leaves) + " leaves for " + std::to_string(want) + " keys)";
			}
			expect(t && bad.empty(), "tree leaves " + rest, t ? "not exactly once:" + bad : "no such tree");
		} else if (cmd == "tab" && win && !win->find("mui.tabs") && find_tree(win, "cheats.tree")) {
			// The cheat window's sections are tree nodes: open the group and select the section.
			Mui_tree* t = find_tree(win, "cheats.tree");
			if (t->has_node(rest)) {
				// A click on a node focuses the tree first, which ends text input in a search box.
				win->set_focus(t);
				t->reveal(rest);
				t->select(rest);
			} else {
				expect(false, "tab " + rest, "no such section");
			}
		} else if (cmd == "tab") {
			TileRect r;
			if (win && win->widget_rect("mui.tabs." + rest, r)) {
				float wx;
				float wy;
				if (layer_to_window(win, r.x + r.w / 2, r.y + r.h / 2, wx, wy)) {
					push_click(wx, wy, SDL_BUTTON_LEFT);
				}
			} else {
				expect(false, "tab " + rest, "no such tab");
			}
		} else if (cmd == "shot") {
			if (win) {
				win->force_paint();
			} else {
				gwin->set_all_dirty();
				gwin->paint();
			}
			gwin->show(true);
			int           w   = 0;
			int           h   = 0;
			SDL_IOStream* dst = SDL_IOFromFile(rest.c_str(), "wb");
			const bool    ok  = dst && gwin->get_win()->screenshot_display(dst, w, h);
			std::cout << "MUI-TEST info shot " << rest << " " << w << "x" << h << std::endl;
			if (!ok) {
				expect(false, "shot " + rest, "write error");
			}
		} else if (cmd == "expect-config") {
			std::string key;
			std::string want;
			args >> key;
			std::getline(args, want);
			const auto wb = want.find_first_not_of(' ');
			want          = wb == std::string::npos ? std::string() : want.substr(wb);
			std::string got;
			if (config->key_exists(key)) {
				config->value(key, got, "");
			} else {
				got = "<absent>";
			}
			expect(got == want, "config " + key + " = " + want, got);
		} else if (cmd == "expect-binding") {
			// expect-binding KEY ACTION [PARAMS...] | none
			std::string spec;
			args >> spec;
			std::string want;
			std::getline(args, want);
			const auto wb         = want.find_first_not_of(' ');
			want                  = wb == std::string::npos ? std::string() : want.substr(wb);
			const std::string got = binding_of(spec);
			expect(got == want, "binding " + spec + " = " + want, got);
		} else if (cmd == "expect-keysfile") {
			// expect-keysfile has|lacks|absent [TEXT]: the file the keys setting names.
			std::string how;
			args >> how;
			std::string text;
			std::getline(args, text);
			const auto tb          = text.find_first_not_of(' ');
			text                   = tb == std::string::npos ? std::string() : text.substr(tb);
			const std::string path = keys_file_path();
			std::string       body;
			bool              exists = false;
			if (path != "(default)") {
				if (auto in = U7open_in(path.c_str(), true)) {
					exists = true;
					std::ostringstream all;
					all << in->rdbuf();
					body = all.str();
				}
			}
			if (how == "absent") {
				expect(!exists, "keys file absent", path + (exists ? " exists" : ""));
			} else if (how == "has") {
				expect(exists && body.find(text) != std::string::npos, "keys file has " + text,
					   exists ? "text missing" : "no file");
			} else if (how == "lacks") {
				expect(exists && body.find(text) == std::string::npos, "keys file lacks " + text,
					   exists ? "text present" : "no file");
			} else {
				expect(false, "expect-keysfile " + how, "has|lacks|absent");
			}
		} else if (cmd == "expect-keys-categories") {
			// Every key row has exactly one known purpose, and the purposes' tree nodes count them all.
			Mui_keys_model model;
			int            in_nodes = 0;
			std::string    bad;
			for (const auto& r : model.rows()) {
				const auto& all = Mui_keys_model::categories();
				if (std::find(all.begin(), all.end(), r.category) == all.end()) {
					bad += " " + r.id;
				}
			}
			for (const auto& cat : Mui_keys_model::categories()) {
				for (const auto& r : model.rows()) {
					in_nodes += r.category == cat ? 1 : 0;
				}
			}
			expect(!model.rows().empty() && bad.empty() && in_nodes == int(model.rows().size()), "keys categories",
				   bad.empty() ? std::to_string(in_nodes) + " of " + std::to_string(model.rows().size()) : "no purpose:" + bad);
		} else if (cmd == "expect-keys-roundtrip") {
			// The editor's snapshot of the live keys reads back as the same keys.
			Mui_keys_model model;
			KeyBinder      scratch;
			scratch.LoadFromText(model.snapshot(), KeyBinder::Source::file);
			const auto want = flatten_bindings(keybinder ? keybinder->ListBindings() : std::vector<KeyBinder::Binding>(), true);
			const auto got  = flatten_bindings(scratch.ListBindings(), false);
			expect(!want.empty() && want == got, "keys round trip",
				   std::to_string(got.size()) + " keys read back, " + std::to_string(want.size()) + " expected");
		} else if (
				cmd == "tree-expand" || cmd == "tree-collapse" || cmd == "tree-select" || cmd == "tree-reveal"
				|| cmd == "tree-expand-all") {
			// tree-expand TREE NODE (also -collapse, -select, -reveal, -expand-all).
			std::string tid;
			std::string node;
			args >> tid >> node;
			Mui_tree* t = find_tree(win, tid);
			if (!t || !t->has_node(node)) {
				expect(false, cmd + " " + rest, t ? "no such node" : "no such tree");
			} else if (cmd == "tree-expand") {
				t->expand(node);
			} else if (cmd == "tree-collapse") {
				t->collapse(node);
			} else if (cmd == "tree-select") {
				t->select(node);
			} else if (cmd == "tree-reveal") {
				t->reveal(node);
			} else {
				t->expand_all_under(node);
			}
		} else if (cmd == "tree-state") {
			// tree-state TREE STATE...: set the open and selected nodes from a state string.
			std::string tid;
			args >> tid;
			std::string text;
			std::getline(args, text);
			Mui_tree* t = find_tree(win, tid);
			if (!t) {
				expect(false, "tree-state " + tid, "no such tree");
			} else {
				t->state.parse(text);
				t->invalidate();
			}
		} else if (cmd == "expect-tree") {
			// expect-tree TREE NODE open|closed|selected|visible|hidden
			std::string tid;
			std::string node;
			std::string want;
			args >> tid >> node >> want;
			Mui_tree* t  = find_tree(win, tid);
			bool      ok = false;
			if (t && t->has_node(node)) {
				TileRect r;
				if (want == "open") {
					ok = t->is_open(node);
				} else if (want == "closed") {
					ok = !t->is_open(node);
				} else if (want == "selected") {
					ok = t->is_selected(node);
				} else if (want == "visible") {
					ok = t->find_part(tid + "." + node, r);
				} else if (want == "hidden") {
					ok = !t->find_part(tid + "." + node, r);
				}
			}
			expect(ok, "tree " + rest, t ? t->value_text() : "no such tree");
		} else if (cmd == "expect-tree-visible") {
			// Number of rows showing.
			std::string tid;
			int         want = 0;
			args >> tid >> want;
			Mui_tree* t = find_tree(win, tid);
			expect(t && t->visible_count() == want, "tree rows " + rest, t ? std::to_string(t->visible_count()) : "no such tree");
		} else if (cmd == "set-config") {
			// set-config KEY VALUE (in memory and in the throwaway config only).
			std::string key;
			std::string value;
			args >> key;
			std::getline(args, value);
			const auto vb = value.find_first_not_of(' ');
			value         = vb == std::string::npos ? std::string() : value.substr(vb);
			if (value == "none") {
				config->remove(key, true);
			} else {
				config->set(key, value, true);
			}
			if (key.rfind("config/shortcutbar/", 0) == 0 || key == "config/gameplay/menu_opacity") {
				Custom_bar::sync();
			}
			if (key == "config/gameplay/smooth_walking") {
				gwin->set_smooth_walk(value == "yes");
			}
			if (key.rfind("config/gameplay/party_formation/", 0) == 0) {
				Party_formation_refresh_config();
			}
			if (key == "config/video/smooth_zoom") {
				Smooth_zoom::refresh_config();
			}
			if (key.rfind("config/video/sun_tint/", 0) == 0) {
				Game_window::get_instance()->get_clock()->reload_sun_tint(true);
			}
			if (key.rfind("config/video/seasons/", 0) == 0) {
				Season_system::refresh_config();
			}
			if (key == "config/gameplay/combat/health_bars") {
				Combat::health_bars = value == "yes";
			}
			if (key.rfind("config/video/hires_overlays/", 0) == 0) {
				Hires_overlay::refresh_config();
			}
		} else if (cmd == "teleport") {
			// teleport X Y [LIFT [MAP] [eggs]]: move the party at once and paint. Eggs are skipped unless
			// "eggs" is given; MAP (a number) moves the party to that map, as a usecode move with a map does.
			int tx = 0;
			int ty = 0;
			int tz = 0;
			args >> tx >> ty >> tz;
			int         map  = -1;
			bool        eggs = false;
			std::string word;
			while (args >> word) {
				if (word == "eggs") {
					eggs = true;
				} else {
					map = std::atoi(word.c_str());
				}
			}
			gwin->teleport_party(Tile_coord(tx, ty, tz), !eggs, map);
		} else if (cmd == "expect-avatar-map") {
			// expect-avatar-map N: the Avatar and the view are on map N.
			int want = -1;
			args >> want;
			const int got = gwin->get_main_actor()->get_map_num();
			expect(got == want && gwin->get_map()->get_num() == want, cmd + " " + rest, "map " + std::to_string(got));
		} else if (cmd == "expect-pos") {
			// expect-pos X Y Z: the Avatar stands on this tile.
			int tx = 0;
			int ty = 0;
			int tz = 0;
			args >> tx >> ty >> tz;
			const Tile_coord at = gwin->get_main_actor()->get_tile();
			expect(at.tx == tx && at.ty == ty && at.tz == tz, cmd + " " + rest,
				   std::to_string(at.tx) + " " + std::to_string(at.ty) + " " + std::to_string(at.tz));
		} else if (cmd == "expect-options-coverage") {
			// expect-options-coverage [ROWS]: every row of the six Options tables is in the tree
			// once, every config key under one group; ROWS (optional) is the row count of the tables.
			int want = -1;
			args >> want;
			std::vector<std::string> problems;
			const int                rows = Mui_options_model::check_tree(problems);
			std::string              text = std::to_string(rows) + " rows";
			for (const auto& pr : problems) {
				text += "; " + pr;
			}
			expect(problems.empty() && (want < 0 || want == rows), "options coverage " + rest, text);
		} else if (cmd == "expect-manifest") {
			// expect-manifest: the settings manifest is complete and consistent (see manifest_problems()).
			const auto  problems = manifest_problems();
			std::string text     = std::to_string(Mui_manifest::entries().size()) + " entries";
			for (const auto& pr : problems) {
				text += "; " + pr;
			}
			expect(problems.empty(), "manifest", text);
		} else if (cmd == "expect-presets") {
			// expect-presets: choosing a preset sets its rows and shows it; changing a row shows Custom.
			const auto  problems = preset_problems();
			std::string text     = "ok";
			for (const auto& pr : problems) {
				text += "; " + pr;
			}
			expect(problems.empty(), "presets", text);
		} else if (cmd == "expect-window-style") {
			// expect-window-style WINDOW STYLE: the style Mui::window_style() gives that window.
			std::string window;
			std::string want;
			args >> window >> want;
			const std::string got = Mui::window_style(window.c_str());
			expect(got == want, "window style " + window + " " + want, got);
		} else if (cmd == "options-roundtrip") {
			// Apply and read back every Options row (see options_roundtrip()).
			std::vector<std::string> problems;
			int                      tested  = 0;
			int                      skipped = 0;
			options_roundtrip(problems, tested, skipped);
			std::string text = std::to_string(tested) + " rows, " + std::to_string(skipped) + " skipped";
			for (const auto& pr : problems) {
				text += "; " + pr;
			}
			std::cout << "MUI-TEST info roundtrip " << text << '\n' << std::flush;
			expect(problems.empty() && tested > 0, "options roundtrip", text);
		} else if (cmd == "expect-control-metrics") {
			// expect-control-metrics: every control of the window has the one look of its kind
			// (R6): buttons, toggles, segmented controls, dropdowns, sliders and text fields are
			// the control height; command buttons are at least the standard width; toggles are
			// all one width.
			if (!win) {
				expect(false, "control-metrics", "no themed window");
			} else {
				win->force_paint();
				const float s        = win->get_scale();
				const int   ch       = std::max(1, int(std::lround(win->theme().metrics.control_h * s)));
				const int   bw       = std::max(1, int(std::lround(Mui_window::button_w_ref * s)));
				int         toggle_w = -1;
				int         n        = 0;
				std::string bad;
				for (Mui_widget* w : win->all_widgets()) {
					if (!w->visible || w->rect.w <= 0 || w->rect.h <= 0) {
						continue;
					}
					const char* kind = nullptr;
					auto*       b    = dynamic_cast<Mui_button*>(w);
					if (b && b->style != Mui_button::Style::flat) {
						kind = "button";
						if (!b->text.empty() && w->rect.w < bw && (!w->parent || w->rect.w < w->parent->rect.w)) {
							bad += " " + w->id + " narrow " + std::to_string(w->rect.w);
						}
					} else if (dynamic_cast<Mui_toggle*>(w)) {
						kind = "toggle";
						if (toggle_w >= 0 && w->rect.w != toggle_w) {
							bad += " " + w->id + " toggle width " + std::to_string(w->rect.w);
						}
						toggle_w = w->rect.w;
					} else if (dynamic_cast<Mui_segmented*>(w)) {
						kind = "segmented";
					} else if (dynamic_cast<Mui_dropdown*>(w)) {
						kind = "dropdown";
					} else if (dynamic_cast<Mui_slider*>(w)) {
						kind = "slider";
					} else if (dynamic_cast<Mui_text_field*>(w)) {
						kind = "text";
					}
					if (!kind) {
						continue;
					}
					n++;
					if (w->rect.h != ch) {
						bad += " " + w->id + " " + kind + " height " + std::to_string(w->rect.h);
					}
				}
				expect(bad.empty(), "control-metrics (" + std::to_string(n) + " controls)", bad);
			}
		} else if (cmd == "expect-text-fits") {
			// expect-text-fits [TARGET]: no single-line text the window draws is taller or wider than its box
			// (nothing clipped at this text size), and the window is on the display.
			std::string spec;
			args >> spec;
			std::vector<std::string> clips;
			Mui_painter::clip_audit = &clips;
			Mui_frame_rects f;
			std::string     why;
			const bool      ok_frame = target_frame(win, spec, f, why);
			Mui_painter::clip_audit  = nullptr;
			if (!ok_frame) {
				expect(false, cmd + " " + rest, why);
			} else {
				std::string bad;
				for (size_t i = 0; i < clips.size() && i < 4; i++) {
					bad += " " + clips[i] + ";";
				}
				Image_window* iw = gwin->get_win();
				if (f.frame.x < 0 || f.frame.y < 0 || f.frame.x + f.frame.w > iw->get_display_width()
					|| f.frame.y + f.frame.h > iw->get_display_height()) {
					bad += " window off the display";
				}
				std::cout << "MUI-TEST info text-size " << Mui_theme::text_percent() << "% " << (spec.empty() ? "window" : spec)
						  << ": " << clips.size() << " clipped" << std::endl;
				expect(bad.empty(),
					   "text fits " + (spec.empty() ? std::string("window") : spec) + " at "
							   + std::to_string(Mui_theme::text_percent()) + "%",
					   bad);
			}
		} else if (cmd == "expect-fonts-roles" || cmd == "font-audit-row") {
			// expect-fonts-roles [TARGET]: every text the window draws is in a theme role at
			// that role's size for the menu scale (one body, one heading, one small size; the
			// title role for the title). font-audit-row NAME FILE [TARGET]: the same, also
			// appended as a row of a Markdown table (window, style, display, sizes, result).
			std::string name;
			std::string file;
			if (cmd == "font-audit-row") {
				args >> name >> file;
			}
			std::string spec;
			args >> spec;
			std::vector<Mui_font_use> uses;
			Mui_painter::font_audit = &uses;
			Mui_frame_rects f;
			std::string     why;
			const bool      ok_frame = target_frame(win, spec, f, why);
			Mui_painter::font_audit  = nullptr;
			if (!ok_frame || !f.theme) {
				expect(false, cmd + " " + rest, why);
			} else {
				std::map<int, std::set<int>> by_role;
				std::string                  bad;
				for (const auto& u : uses) {
					by_role[int(u.role)].insert(u.px);
					const int want = int(std::lround(float(f.theme->font(u.role).px) * f.scale * Mui_theme::text_mul()));
					if (Mui_theme::text_percent() != 100) {
						// Not 100%: the font really is that size (the TrueType fonts), not a snapped bitmap size.
						const Mui_text_font* pf = Mui_fonts::get().pick(f.theme->font(u.role).face, u.px);
						if (!pf || pf->get_px() != u.px) {
							bad += " role " + std::to_string(int(u.role)) + " " + std::to_string(u.px) + "px not exact";
						}
					}
					if (u.px != want && bad.find(std::to_string(u.px) + "px") == std::string::npos) {
						bad += " role " + std::to_string(int(u.role)) + " at " + std::to_string(u.px) + "px (not "
							   + std::to_string(want) + ")";
					}
				}
				static const char* role_names[] = {"title", "heading", "body", "small", "mono"};
				std::string        sizes;
				for (const auto& [role, set] : by_role) {
					sizes += std::string(sizes.empty() ? "" : ", ") + role_names[std::clamp(role, 0, 4)];
					for (const int v : set) {
						sizes += " " + std::to_string(v);
					}
				}
				std::cout << "MUI-TEST info fonts " << (spec.empty() ? "window" : spec) << ": " << sizes << " (" << uses.size()
						  << " texts)" << std::endl;
				if (!file.empty()) {
					std::ofstream out(file, std::ios::app);
					Image_window* iw = gwin->get_win();
					out << "| " << name << " | " << Mui::menu_style() << " | " << iw->get_display_width() << "x"
						<< iw->get_display_height() << " | " << sizes << " | " << (bad.empty() ? "pass" : "FAIL" + bad) << " |\n";
				}
				expect(bad.empty() && !uses.empty(),
					   "fonts " + (name.empty() ? (spec.empty() ? std::string("window") : spec) : name) + " in role sizes",
					   uses.empty() ? std::string("no text") : bad);
			}
		} else if (cmd == "expect-focus-walk") {
			// expect-focus-walk: Tab alone reaches every control of the window (R11), and comes
			// back round to where it started.
			if (!win) {
				expect(false, "focus-walk", "no themed window");
			} else {
				win->force_paint();
				std::set<std::string> want;
				for (Mui_widget* w : win->all_widgets()) {
					if (w->focusable && w->is_live() && w->visible && w->rect.w > 0 && !w->id.empty()) {
						want.insert(w->id);
					}
				}
				std::set<std::string> seen;
				std::string           start = win->get_focus() ? win->get_focus()->id : std::string();
				bool                  round = false;
				seen.insert(start);
				for (size_t i = 0; i < want.size() + 3; i++) {
					win->key_down(SDLK_TAB, 0);
					const std::string id = win->get_focus() ? win->get_focus()->id : std::string();
					if (start.empty()) {
						start = id;    // Nothing had the focus: the first Tab gives it.
						seen.insert(id);
						continue;
					}
					if (id == start) {
						round = true;
						break;
					}
					seen.insert(id);
				}
				std::string missing;
				for (const auto& id : want) {
					if (!seen.count(id)) {
						missing += " " + id;
					}
				}
				expect(missing.empty() && round, "focus-walk " + std::to_string(want.size()) + " controls",
					   missing.empty() ? std::string("did not come round") : "not reached:" + missing);
			}
		} else if (cmd == "expect-pad-walk") {
			// expect-pad-walk: the four pad directions alone reach every control of the window
			// (and of its overlay, when one is open) from the first one.
			if (!win) {
				expect(false, "pad-walk", "no themed window");
			} else {
				win->force_paint();
				int               n       = 0;
				const std::string missing = win->pad_walk_missing(n);
				expect(missing.empty() && n > 0, "pad-walk " + std::to_string(n) + " controls",
					   missing.empty() ? "none found" : "not reached:" + missing);
			}
		} else if (cmd == "expect-min-hit-size") {
			// expect-min-hit-size: every control of the window is at least the minimum hit target
			// (32 reference pixels at the menu scale, never below 24 display pixels).
			if (!win) {
				expect(false, "min-hit-size", "no themed window");
			} else {
				win->force_paint();
				const int   min = std::max(24, int(std::lround(Mui_window::min_hit_ref * win->get_scale())) - 1);
				std::string small;
				int         n = 0;
				for (Mui_widget* w : win->all_widgets()) {
					if (!w->focusable || !w->is_live() || !w->visible || w->rect.w <= 0) {
						continue;
					}
					n++;
					if (w->rect.w < min || w->rect.h < min) {
						small += " " + w->id + " " + std::to_string(w->rect.w) + "x" + std::to_string(w->rect.h);
					}
				}
				expect(small.empty(), "min-hit-size " + std::to_string(min) + " (" + std::to_string(n) + " controls)", small);
			}
		} else if (cmd == "expect-title") {
			// expect-title TEXT: the title of the window on top.
			expect(win && win->get_title_text() == rest, "title " + rest, win ? win->get_title_text() : "no window");
		} else if (cmd == "expect-tree-box") {
			// expect-tree-box ID: the tree's +/- box is the shared size (R7): five eighths of a
			// row, 20 reference pixels at the control height of 32.
			Mui_tree* t = find_tree(win, rest);
			if (!t) {
				expect(false, "tree-box " + rest, "no tree");
			} else {
				win->force_paint();
				const int row  = std::max(1, int(std::lround(win->theme().metrics.control_h * win->get_scale())));
				const int want = Mui_tree::box_size(row);
				expect(t->get_box_px() == want && want >= int(std::lround(20 * win->get_scale())),
					   "tree-box " + rest + " " + std::to_string(want), std::to_string(t->get_box_px()));
			}
		} else if (cmd == "expect-frame-metrics") {
			// expect-frame-metrics [TARGET] [search|nosearch]: the window's title bar, X and
			// search box are where Mui_window::frame_layout puts them for its size, the X
			// is at least the minimum hit target, and the search box is there or not.
			std::string spec;
			std::string want_search;
			args >> spec >> want_search;
			if (spec == "search" || spec == "nosearch") {
				want_search = spec;
				spec.clear();
			}
			Mui_frame_rects f;
			std::string     why;
			if (!target_frame(win, spec, f, why)) {
				expect(false, "frame-metrics " + rest, why);
			} else {
				std::cout << "MUI-TEST info frame-metrics " << (spec.empty() ? "window" : spec) << ": " << frame_text(f)
						  << std::endl;
				const Mui_frame_rects ref
						= Mui_window::frame_layout(*f.theme, f.scale, f.frame, f.search.w > 0 ? Mui_window::search_w_ref : 0);
				std::string d = frame_diff(f, ref, false);
				if (f.close.w < int(std::lround(Mui_window::min_hit_ref * f.scale))) {
					d += " X below the minimum hit size";
				}
				if (want_search == "search" && f.search.w <= 0) {
					d += " no search box";
				} else if (want_search == "nosearch" && f.search.w > 0) {
					d += " has a search box";
				}
				if (win && win->has_tick_tab()) {
					d += " checkmark tab beside the X";
				}
				expect(d.empty(), "frame-metrics " + (spec.empty() ? std::string("window") : spec) + " standard", d);
			}
		} else if (cmd == "frame-metrics-store") {
			// frame-metrics-store NAME [TARGET]: keep a window's frame (the reference).
			std::string name;
			std::string spec;
			args >> name >> spec;
			Mui_frame_rects f;
			std::string     why;
			if (!target_frame(win, spec, f, why)) {
				expect(false, "frame-metrics-store " + rest, why);
			} else {
				st.frames[name] = f;
				std::cout << "MUI-TEST info frame-metrics stored " << name << ": " << frame_text(f) << std::endl;
			}
		} else if (cmd == "frame-metrics-same") {
			// frame-metrics-same NAME [TARGET]: same title bar height and top, X size and
			// place, title text inset, search box size and place (when both have one), and
			// the first filter's place (when both have filters) as the stored frame.
			std::string name;
			std::string spec;
			args >> name >> spec;
			Mui_frame_rects f;
			std::string     why;
			const auto      it = st.frames.find(name);
			if (it == st.frames.end()) {
				expect(false, "frame-metrics-same " + rest, "nothing stored as " + name);
			} else if (!target_frame(win, spec, f, why)) {
				expect(false, "frame-metrics-same " + rest, why);
			} else {
				std::cout << "MUI-TEST info frame-metrics " << (spec.empty() ? "window" : spec) << ": " << frame_text(f)
						  << std::endl;
				const std::string d = frame_diff(f, it->second, true);
				expect(d.empty(), "frame-metrics " + (spec.empty() ? std::string("window") : spec) + " same as " + name, d);
			}
		} else if (cmd == "expect-window-size-near") {
			// expect-window-size-near NAME PCT [TARGET]: width and height within PCT percent of
			// the stored frame's.
			std::string name;
			int         pct = 5;
			std::string spec;
			args >> name >> pct >> spec;
			Mui_frame_rects f;
			std::string     why;
			const auto      it = st.frames.find(name);
			if (it == st.frames.end()) {
				expect(false, "expect-window-size-near " + rest, "nothing stored as " + name);
			} else if (!target_frame(win, spec, f, why)) {
				expect(false, "expect-window-size-near " + rest, why);
			} else {
				const TileRect& a  = f.frame;
				const TileRect& b  = it->second.frame;
				const int       dw = std::abs(a.w - b.w) * 100;
				const int       dh = std::abs(a.h - b.h) * 100;
				const bool      ok = dw <= pct * b.w && dh <= pct * b.h;
				expect(ok,
					   "window size " + (spec.empty() ? std::string("window") : spec) + " within " + std::to_string(pct) + "% of "
							   + name,
					   std::to_string(a.w) + "x" + std::to_string(a.h) + " vs " + std::to_string(b.w) + "x" + std::to_string(b.h));
			}
		} else if (cmd == "expect-aspect-near") {
			// expect-aspect-near NAME PCT [TARGET]: width : height within PCT percent of the stored frame's
			// (the proportion rule: windows share an aspect ratio, not a size).
			std::string name;
			int         pct = 3;
			std::string spec;
			args >> name >> pct >> spec;
			Mui_frame_rects f;
			std::string     why;
			const auto      it = st.frames.find(name);
			if (it == st.frames.end()) {
				expect(false, "expect-aspect-near " + rest, "nothing stored as " + name);
			} else if (!target_frame(win, spec, f, why)) {
				expect(false, "expect-aspect-near " + rest, why);
			} else {
				const TileRect& a = f.frame;
				const TileRect& b = it->second.frame;
				// a.w / a.h against b.w / b.h, cross-multiplied.
				const long lhs = long(a.w) * b.h;
				const long rhs = long(b.w) * a.h;
				const bool ok  = std::labs(lhs - rhs) * 100 <= long(pct) * rhs;
				expect(ok,
					   "aspect " + (spec.empty() ? std::string("window") : spec) + " within " + std::to_string(pct) + "% of "
							   + name,
					   std::to_string(a.w) + "x" + std::to_string(a.h) + " vs " + std::to_string(b.w) + "x" + std::to_string(b.h));
			}
		} else if (cmd == "expect-panel-rule") {
			// expect-panel-rule: the side panel size (Mui_window::panel_size) is the main window's height
			// and panel_w_ref : main_w_ref of its width, clamped as the main size is.
			int           mw = 0;
			int           mh = 0;
			int           pw = 0;
			int           ph = 0;
			Image_window* iw = Game_window::get_instance()->get_win();
			const float   s  = Mui_theme::ui_scale(iw->get_display_width(), iw->get_display_height(), Mui::menu_scale());
			Mui_window::main_size(iw->get_display_width(), iw->get_display_height(), s, mw, mh);
			Mui_window::panel_size(iw->get_display_width(), iw->get_display_height(), s, pw, ph);
			const int  want = int(std::lround(float(mw) * Mui_window::panel_w_ref / Mui_window::main_w_ref));
			const bool ok   = ph == mh && std::abs(pw - want) <= 1;
			expect(ok, "panel size follows the rule",
				   "main " + std::to_string(mw) + "x" + std::to_string(mh) + " panel " + std::to_string(pw) + "x"
						   + std::to_string(ph));
		} else if (cmd == "expect-standard") {
			// The shell conventions hold for the window on top.
			if (!win) {
				expect(false, "standard", "no themed window");
			} else {
				win->force_paint();
				const auto rep = win->check_standard();
				expect(rep.ok(), "standard", rep.text());
			}
		} else if (cmd == "drag-title") {
			// drag-title DX DY: press on the title bar, move, release (layer pixels).
			int dx = 0;
			int dy = 0;
			args >> dx >> dy;
			float x0;
			float y0;
			float x1;
			float y1;
			if (!win) {
				expect(false, "drag-title " + rest, "no themed window");
			} else {
				win->force_paint();
				const TileRect f = win->get_frame_rect();
				const TileRect t = win->get_title_rect();
				st.frame_x       = f.x;
				st.frame_y       = f.y;
				const int sx     = f.x + f.w / 3;
				const int sy     = t.y + t.h / 2;
				if (layer_to_window(win, sx, sy, x0, y0) && layer_to_window(win, sx + dx, sy + dy, x1, y1)) {
					push_drag(x0, y0, x1, y1);
				} else {
					expect(false, "drag-title " + rest, "unmappable");
				}
			}
		} else if (cmd == "expect-frame-moved") {
			// expect-frame-moved DX DY: the frame is that far from where drag-title found it.
			int dx = 0;
			int dy = 0;
			args >> dx >> dy;
			const TileRect    f   = win ? win->get_frame_rect() : TileRect(0, 0, 0, 0);
			const std::string got = std::to_string(f.x - st.frame_x) + " " + std::to_string(f.y - st.frame_y);
			expect(win && f.x - st.frame_x == dx && f.y - st.frame_y == dy, "frame moved " + rest, got);
		} else if (cmd == "expect-frame-on-screen") {
			expect(win && win->title_on_screen(), "title bar on screen", win ? "off screen" : "no themed window");
		} else if (cmd == "expect-opacity") {
			int want = 0;
			args >> want;
			expect(win && win->get_opacity() == want, "opacity " + rest,
				   win ? std::to_string(win->get_opacity()) : "no themed window");
		} else if (cmd == "expect-layer") {
			// expect-layer fg|bg WIDGET|frame opaque|clear: the pixel at a widget's centre (or the
			// middle of the frame's top edge) is drawn in that layer or is transparent.
			std::string which;
			std::string target;
			std::string want;
			args >> which >> target >> want;
			int x = 0;
			int y = 0;
			if (win) {
				win->force_paint();
				TileRect r;
				if (target == "frame") {
					r = win->get_frame_rect();
					x = r.x + r.w / 2;
					y = r.y;
				} else if (win->widget_rect(target, r)) {
					x = r.x + r.w / 2;
					y = r.y + r.h / 2;
				}
			}
			const int  px        = win ? win->layer_pixel(which == "bg", x, y) : -1;
			const bool is_opaque = px >= 0 && px != 255;
			expect(win && is_opaque == (want == "opaque"), "layer " + rest, std::to_string(px));
		} else if (cmd == "tip-hover") {
			expect(win && win->test_hover(rest), "tip-hover " + rest, "no such widget");
		} else if (cmd == "expect-tooltip") {
			const std::string got = win ? win->tooltip_text() : std::string();
			expect(rest == "none" ? got.empty() : (!got.empty() && got == rest), "tooltip " + rest, got);
		} else if (cmd == "expect-widget") {
			std::string id;
			std::string want;
			args >> id;
			std::getline(args, want);
			const auto wb = want.find_first_not_of(' ');
			want          = wb == std::string::npos ? std::string() : want.substr(wb);
			Mui_widget* w = win ? win->find(id) : nullptr;
			expect(w && w->value_text() == want, "widget " + id + " = " + want, w ? w->value_text() : "<missing>");
		} else if (cmd == "expect-has") {
			// The widget exists (any value).
			expect(win && win->find(rest), "has widget " + rest, win ? "<missing>" : "no themed window");
		} else if (cmd == "expect-game-area") {
			// Game area in effect: W H.
			Image_window*     iw  = gwin->get_win();
			const std::string got = std::to_string(iw->get_game_width()) + " " + std::to_string(iw->get_game_height());
			expect(got == rest, "game area " + rest, got);
		} else if (cmd == "audio-music") {
			// audio-music TRACK: start a music track the way the engine does (so a crossfade, if on, takes it over).
			int track = 0;
			args >> track;
			Audio::get_ptr()->start_music(track, true);
		} else if (cmd == "audio-sting") {
			// audio-sting quest ID STATUS | place NAME: the event the journal or the world map sends (a sting if a rule names it).
			std::string kind;
			std::string name;
			std::string status;
			args >> kind >> name >> status;
			const int chan = kind == "quest" ? Audio_mix::get().sting_quest(name, status) : Audio_mix::get().sting_place(name);
			std::cout << "MUI-TEST info audio-sting " << rest << " channel " << chan << std::endl;
		} else if (cmd == "audio-stop-music") {
			Audio::get_ptr()->stop_music();
		} else if (cmd == "audio-sfx") {
			// audio-sfx NUM DX DY [LIFT]: play sound NUM at the tile DX, DY (east, south) from the Avatar, as a world sound.
			int num  = 0;
			int dx   = 0;
			int dy   = 0;
			int lift = 0;
			args >> num >> dx >> dy >> lift;
			const Tile_coord at   = gwin->get_main_actor()->get_tile();
			const int        chan = Audio::get_ptr()->play_sound_effect(
                    num, Tile_coord(at.tx + dx, at.ty + dy, at.tz + lift), AUDIO_MAX_VOLUME, 0);
			std::cout << "MUI-TEST info audio-sfx " << rest << " channel " << chan << std::endl;
		} else if (cmd == "audio-sfx-centre") {
			// audio-sfx-centre NUM: play sound NUM with no position (always centred).
			int num = 0;
			args >> num;
			const int chan = Audio::get_ptr()->play_sound_effect(num);
			std::cout << "MUI-TEST info audio-sfx-centre " << rest << " channel " << chan << std::endl;
		} else if (cmd == "expect-audio-mix") {
			// expect-audio-mix crossfade|positional on|off: the option is on and its data file loaded.
			std::string what;
			std::string want;
			args >> what >> want;
			const Audio_mix& mix = Audio_mix::get();
			const bool on = what == "crossfade" ? mix.crossfade_active() : what == "positional" ? mix.positional_active() : false;
			const std::string got = on ? "on" : "off";
			expect(got == want, "audio mix " + rest, got);
		} else if (cmd == "expect-audio-place") {
			// expect-audio-place SFX DX DY LIFT stock|model: the mixer numbers for a sound DX, DY tiles from the Avatar are
			// the stock ones (option off), or the model's (option on). Both come from the engine's own functions.
			int         sfx  = 0;
			int         dx   = 0;
			int         dy   = 0;
			int         lift = 0;
			std::string want;
			args >> sfx >> dx >> dy >> lift >> want;
			const Tile_coord at = gwin->get_main_actor()->get_tile();
			const Tile_coord to(at.tx + dx, at.ty + dy, at.tz + lift);
			int              distance = 0;
			int              balance  = 0;
			bool             centred  = false;
			const bool       model    = Audio_mix::get().place(sfx, to, distance, balance, centred);
			if (!model) {
				Audio::get_2d_position_for_tile(to, distance, balance);
			}
			const Audiomix::Placement stock = Audiomix::stock_placement(dx, dy, to.tz, at.tz);
			// The stock numbers are read from the window centre and the camera's lift; with the camera on the Avatar they
			// are the same tile.
			const bool same_as_stock
					= (distance > 256 && stock.distance > 256) || (distance == stock.distance && balance == stock.balance);
			std::cout << "MUI-TEST info audio-place " << rest << " -> distance " << distance << " balance " << balance << " ("
					  << (model ? "model" : "stock") << ")" << std::endl;
			expect((want == "model") == model && (want == "model" || same_as_stock), "audio place " + rest,
				   std::string(model ? "model" : "stock") + " " + std::to_string(distance) + " " + std::to_string(balance));
		} else if (cmd == "expect-zoom") {
			// expect-zoom in|normal|out|off: the smooth zoom's level (off: not active), once it has settled.
			const Smooth_zoom& z   = Smooth_zoom::get();
			const int          l   = z.level();
			const std::string  got = !z.active() ? "off" : z.easing() ? "easing" : l > 0 ? "in" : l < 0 ? "out" : "normal";
			expect(got == rest, "zoom " + rest, got);
		} else if (cmd == "expect-sun-tint") {
			// expect-sun-tint neutral|warm|cool: the colour the clock puts over the palette (sun_tint.h), once eased.
			const Sun_tint::Rgb& c   = Palette::get_sun_tint();
			const std::string    got = c.neutral() ? "neutral" : c.r > c.b ? "warm" : "cool";
			expect(got == rest, "sun tint " + rest, got);
		} else if (cmd == "expect-moons") {
			// expect-moons off|on|builds=0: a moon is lighting the paint (on), none is (off), or no ceilings were built for
			// one (builds=0, the proof that nothing is computed while the option is off).
			const Shaded_light& light = Shaded_light::get();
			if (rest == "builds=0") {
				expect(light.moon_ceiling_builds() == 0, "moon ceilings none", std::to_string(light.moon_ceiling_builds()));
			} else {
				const std::string got = light.moons_lit() ? "on" : "off";
				expect(got == rest, "moons " + rest, got);
			}
		} else if (cmd == "expect-moon-phase") {
			// expect-moon-phase NAME N: the phase index of the moon called NAME (-1 when there is none).
			std::istringstream args(rest);
			std::string        name;
			int                want = -2;
			args >> name >> want;
			const int got = Shaded_light::get().moon_phase_of(name);
			expect(got == want, "moon phase " + rest, std::to_string(got));
		} else if (cmd == "env-dump") {
			// env-dump LABEL: write the environment foundation's debug dump (config/video/environment/dump_dir).
			std::cout << "MUI-TEST info " << Environment::get().dump(rest) << std::endl;
		} else if (cmd == "expect-roof-weather") {
			// expect-roof-weather tested|hidden|shown|builds=0 or >0: the drops the roof map weather option tested, hid
			// and left shown in paints so far (effects.cc), and the roof map builds. With the options off all stay 0.
			const Environment& env  = Environment::get();
			const std::string  what = rest.substr(0, rest.find_first_of("=>"));
			const long long    got  = what == "tested"   ? env.get_drops_tested()
									  : what == "hidden" ? env.get_drops_hidden()
									  : what == "builds" ? env.get_roof_builds()
														 : env.get_drops_tested() - env.get_drops_hidden();
			const bool         ok   = rest.find('>') != std::string::npos ? got > 0 : got == 0;
			expect(ok, "roof weather " + rest, std::to_string(got));
		} else if (cmd == "lut-look") {
			// lut-look NAME [STRENGTH]: chooses a colour look (bundled or <PATCH>/luts), strength 0-100 (default 100); none turns
			// it off.
			std::istringstream args(rest);
			std::string        look;
			int                strength = 100;
			args >> look >> strength;
			Lut_look::get().set_look(look, strength);
			std::cout << "MUI-TEST info lut-look " << Lut_look::get().get_name() << " " << Lut_look::get().get_strength()
					  << std::endl;
		} else if (cmd == "expect-lut-pixels") {
			// expect-lut-pixels zero|nonzero|reset: the pixels the colour look has graded since the last reset (0 while no look is
			// on).
			const long got = Lut_look::get().pixels();
			if (rest == "reset") {
				Lut_look::get().reset_pixels();
				expect(true, "lut pixels reset", std::to_string(got));
			} else {
				expect((rest == "zero") == (got == 0), "lut pixels " + rest, std::to_string(got));
			}
		} else if (cmd == "expect-env") {
			// expect-env on|off: the environment foundation is running (option on and the grid up).
			const std::string got = Environment::get().active() ? "on" : "off";
			expect(got == rest, "environment " + rest, got);
		} else if (cmd == "expect-env-roof") {
			// expect-env-roof TX TY roof|ceiling|canopy|fade|open: the roof map at a tile (fade: open but inside the fade).
			int         tx = 0;
			int         ty = 0;
			std::string want;
			args >> tx >> ty >> want;
			Environment&      env  = Environment::get();
			const uint8_t     bits = env.columns(tx, ty);
			const std::string got  = (bits & Environment_core::col_roof)      ? "roof"
									 : (bits & Environment_core::col_ceiling) ? "ceiling"
									 : (bits & Environment_core::col_canopy)  ? "canopy"
									 : env.shelter(tx, ty) > 0                ? "fade"
																			  : "open";
			expect(got == want, "roof map " + rest, got);
		} else if (cmd == "expect-env-region") {
			// expect-env-region TX TY NAME|none [HOUR]: the region table at a tile.
			int         tx = 0;
			int         ty = 0;
			std::string want;
			int         hour = -1;
			args >> tx >> ty >> want >> hour;
			const auto*       region = Environment::get().region_at(tx, ty, hour);
			const std::string got    = region ? region->name : "none";
			expect(got == want, "region " + rest, got);
		} else if (cmd == "env-weather") {
			// env-weather KIND: start a weather kind until changed (clear stops all), as the cheat window does.
			Cheat_weather::Kind kind = Cheat_weather::Kind::clear;
			if (!Cheat_weather::from_key(rest, kind)) {
				expect(false, "env-weather " + rest, "unknown kind");
			} else if (kind == Cheat_weather::Kind::clear) {
				Cheat_weather::stop();
			} else {
				Cheat_weather::stop();
				Cheat_weather::start(kind, 0);
			}
		} else if (cmd == "expect-env-weather") {
			// expect-env-weather rain|snow|fog|clear: the weather state's flags.
			const auto&       ws  = Environment::get().weather();
			const std::string got = ws.raining ? "rain" : ws.snowing ? "snow" : ws.fog ? "fog" : "clear";
			expect(got == rest, "environment weather " + rest, got);
		} else if (cmd == "expect-env-level") {
			// expect-env-level snow|wet|wind MIN MAX: the weather state's value is in the range (cover and wetness
			// in percent).
			std::string what;
			int         lo = 0;
			int         hi = 0;
			args >> what >> lo >> hi;
			const auto& ws  = Environment::get().weather();
			const int   got = what == "snow"  ? static_cast<int>(ws.snow * 100.0f + 0.5f)
							  : what == "wet" ? static_cast<int>(ws.wet * 100.0f + 0.5f)
											  : ws.wind;
			expect(got >= lo && got <= hi, "environment " + rest, std::to_string(got));
		} else if (cmd == "expect-env-material") {
			// expect-env-material TX TY CLASS: the material class of the top thing on a tile.
			int         tx = 0;
			int         ty = 0;
			std::string want;
			args >> tx >> ty >> want;
			const std::string got = Environment_core::Material_name(Environment::get().material_at(tx, ty));
			expect(got == want, "material " + rest, got);
		} else if (cmd == "combat") {
			// combat on|off: combat mode, as the C key.
			if ((rest == "on") != gwin->in_combat()) {
				gwin->toggle_combat();
			}
		} else if (cmd == "expect-gliding") {
			// expect-gliding yes|no: an actor or the view is still gliding (smooth walking).
			const bool g = gwin->is_gliding();
			expect(g == (rest == "yes"), "gliding " + rest, g ? "yes" : "no");
		} else if (cmd == "expect-no-widget") {
			Mui_widget* w = win ? win->find(rest) : nullptr;
			expect(win && !w, "no widget " + rest, w ? "present" : "no themed window");
		} else {
			more_commands = true;
		}
		if (!more_commands) {
		} else if (cmd == "expect-widget-atleast") {
			// The widget's value starts with a number of at least N.
			std::string id;
			int         want = 0;
			args >> id >> want;
			Mui_widget*       w   = win ? win->find(id) : nullptr;
			const std::string got = w ? w->value_text() : "<missing>";
			expect(w && std::atoi(got.c_str()) >= want, "widget " + id + " >= " + std::to_string(want), got);
		} else if (cmd == "expect-style") {
			// Theme of the themed window on top.
			const std::string got = win ? win->theme().name : "<no window>";
			expect(got == rest, "style " + rest, got);
		} else if (cmd == "expect-scale") {
			// UI scale of the window on top, in hundredths.
			int want = 0;
			args >> want;
			const int got = win ? int(win->get_scale() * 100 + 0.5f) : -1;
			expect(got == want, "scale " + std::to_string(want), std::to_string(got));
		} else if (cmd == "expect-frame") {
			// Size of the window on top in layer pixels: W H.
			const std::string got
					= win ? std::to_string(win->get_frame_rect().w) + " " + std::to_string(win->get_frame_rect().h) : "<no window>";
			std::cout << "MUI-TEST info frame " << got << std::endl;
			if (!rest.empty()) {
				expect(got == rest, "frame " + rest, got);
			}
		} else if (cmd == "prompt-number") {
			// The number prompt of drag and usecode: MIN MAX STEP DEFAULT.
			int minv = 0;
			int maxv = 0;
			int stp  = 1;
			int def  = 0;
			args >> minv >> maxv >> stp >> def;
			bool      escaped = false;
			const int got     = gwin->get_gump_man()->prompt_for_number(minv, maxv, stp, def, nullptr, &escaped);
			st.last_number    = std::to_string(got) + (escaped ? " escaped" : "");
			std::cout << "MUI-TEST info number " << st.last_number << std::endl;
		} else if (cmd == "expect-number") {
			expect(st.last_number == rest, "number " + rest, st.last_number);
		} else if (cmd == "ask") {
			// A classic Yes/No question (Yesno_gump::ask).
			st.last_answer = Yesno_gump::ask(rest.c_str()) ? "yes" : "no";
			std::cout << "MUI-TEST info answer " << st.last_answer << std::endl;
		} else if (cmd == "expect-answer") {
			expect(st.last_answer == rest, "answer " + rest, st.last_answer);
		} else if (cmd == "expect-focus") {
			Mui_widget* f = win ? win->get_focus() : nullptr;
			expect(f && f->id == rest, "focus " + rest, f ? f->id : "<none>");
		} else if (cmd == "info-chain") {
			// Every focusable control and its rectangle, in Tab order.
			if (win) {
				win->force_paint();
				for (Mui_widget* w : win->all_widgets()) {
					if (w->focusable && w->is_live() && w->visible) {
						std::cout << "MUI-TEST info chain " << w->id << ' ' << w->rect.x << ',' << w->rect.y << ' ' << w->rect.w
								  << 'x' << w->rect.h << ' ' << typeid(*w).name() << std::endl;
					}
				}
			}
		} else if (cmd == "info-widget") {
			Mui_widget* w = win ? win->find(rest) : nullptr;
			std::cout << "MUI-TEST info widget " << rest << " = " << (w ? w->value_text() : std::string("<none>")) << std::endl;
		} else if (cmd == "info-config") {
			std::string got = "<absent>";
			if (config->key_exists(rest)) {
				config->value(rest, got, "");
			}
			std::cout << "MUI-TEST info config " << rest << " = " << got << std::endl;
		} else if (cmd == "info-focus") {
			Mui_widget* f = win ? win->get_focus() : nullptr;
			std::cout << "MUI-TEST info focus " << (f ? f->id : std::string("<none>")) << std::endl;
		} else if (cmd == "focus") {
			Mui_widget* w = win != nullptr ? win->find(rest) : nullptr;
			if (w != nullptr) {
				win->set_focus(w);
			} else {
				expect(false, "focus " + rest, "no such widget");
			}
		} else if (cmd == "expect-text-input") {
			// on: the window on top holds text input and SDL has it on. off: nobody holds it and SDL has it off.
			SDL_Window* sw  = gwin->get_win()->get_screen_window();
			const bool  sdl = SDL_TextInputActive(sw);
			const bool  own = TextInput::owner() != nullptr;
			const bool  ok  = rest == "on" ? (sdl && own && (win == nullptr || TextInput::held_by(win))) : (!sdl && !own);
			expect(ok, "text-input " + rest, std::string("sdl ") + (sdl ? "on" : "off") + ", owner " + (own ? "yes" : "none"));
		} else if (cmd == "expect-text-input-balanced") {
			// Every start has a stop, no takeover, no stray start, no lost input (EXULT_TEXTINPUT_TRACE logs each).
			std::string why;
			const auto  ts = TextInput::stats();
			const bool  ok = TextInput::balanced(&why);
			std::cout << "MUI-TEST info text-input starts " << ts.starts << " stops " << ts.stops << " takeovers " << ts.takeovers
					  << " strays " << ts.strays << " lost " << ts.lost << " unpumped " << ts.unpumped << " ignored " << ts.ignored
					  << '\n'
					  << std::flush;
			expect(ok, "text-input balanced", why);
		} else if (cmd == "expect-text-input-starts") {
			unsigned at_least = 0;
			args >> at_least;
			expect(TextInput::stats().starts >= at_least, "text-input starts >= " + rest,
				   std::to_string(TextInput::stats().starts));
		} else if (cmd == "expect-open") {
			expect(st.last_opened.find(rest) != std::string::npos, "opened " + rest, st.last_opened);
		} else if (cmd == "expect-window") {
			const bool want = rest != "none";
			expect(want == (win != nullptr), "window " + rest, win ? "open" : "none");
		} else if (cmd == "expect-cheat") {
			std::string which;
			std::string onoff;
			args >> which >> onoff;
			bool value = false;
			if (!cheat_flag(which, value)) {
				expect(false, "cheat " + rest, "unknown cheat");
			} else {
				expect(value == (onoff == "on"), "cheat " + rest, value ? "on" : "off");
			}
		} else if (cmd == "expect-time") {
			int d = -1;
			int h = -1;
			int m = -1;
			args >> d >> h >> m;
			Game_clock*       clk = gwin->get_clock();
			const std::string got = std::to_string(clk->get_day()) + " " + std::to_string(clk->get_hour()) + " "
									+ std::to_string(clk->get_minute());
			expect(clk->get_day() == d && clk->get_hour() == h && clk->get_minute() == m, "time " + rest, got);
		} else if (cmd == "expect-weather") {
			// What the lighting is told (Effects_manager::get_shaded_weather), per kind: clear, cloudy,
			// overcast, fog, rain, storm, snow. With shaded light on, the fog it paints is checked too.
			Cheat_weather::Kind kind = Cheat_weather::Kind::clear;
			if (!Cheat_weather::from_key(rest, kind)) {
				expect(false, "weather " + rest, "unknown kind");
			} else {
				Shaded_weather_input in;
				gwin->get_effects()->get_shaded_weather(in);
				const int           num = gwin->get_effects()->get_weather();
				const Shaded_light& sl  = Shaded_light::get();
				bool                ok  = false;
				switch (kind) {
				case Cheat_weather::Kind::clear:
					ok = !in.fog && !in.rain && !in.snow && !in.clouds_effect && num == 0;
					break;
				case Cheat_weather::Kind::cloudy:
					ok = in.clouds_effect && !in.fog && !in.rain && !in.snow && num == 6;
					break;
				case Cheat_weather::Kind::overcast:
					ok = in.clouds_effect && !in.fog && !in.rain && !in.snow && num == 5;
					break;
				case Cheat_weather::Kind::fog:
					ok = in.fog && !in.rain && !in.snow && num == 4 && sl.get_params().fog_density > 0.0f
						 && (!sl.weather_wanted() || sl.get_params().fog != 0);
					break;
				case Cheat_weather::Kind::rain:
					ok = in.rain && in.clouds_effect && !in.snow && !in.fog && num == 0;
					break;
				case Cheat_weather::Kind::storm:
					ok = in.rain && in.clouds_effect && !in.snow && !in.fog && num == 2;
					break;
				case Cheat_weather::Kind::snow:
					ok = in.snow && in.clouds_effect && !in.rain && !in.fog && num == 1;
					break;
				}
				const std::string got = std::string("clouds ") + (in.clouds_effect ? "1" : "0") + " fog " + (in.fog ? "1" : "0")
										+ " rain " + (in.rain ? "1" : "0") + " snow " + (in.snow ? "1" : "0") + " number "
										+ std::to_string(num) + " fog_density " + std::to_string(sl.get_params().fog_density)
										+ " lit_fog " + std::to_string(sl.get_params().fog);
				expect(ok, "weather " + rest, got);
			}
		} else if (cmd == "expect-weather-set") {
			// The kinds running, exactly (words: fog rain storm snow cloudy overcast, or none). A fog
			// counts as soon as it is added, so this can run with the window open (the world held,
			// so no weather egg in reach changes it).
			Effects_manager*     eman = gwin->get_effects();
			Shaded_weather_input in;
			eman->get_shaded_weather(in);
			std::set<std::string> want;
			std::string           word;
			std::istringstream    words(rest);
			while (words >> word) {
				if (word != "none") {
					want.insert(word);
				}
			}
			std::set<std::string> have;
			const bool            storm = eman->has_weather_num(2);
			if (in.fog || eman->has_weather_num(4)) {
				have.insert("fog");
			}
			if (in.rain && !storm) {
				have.insert("rain");
			}
			if (storm) {
				have.insert("storm");
			}
			if (in.snow) {
				have.insert("snow");
			}
			if (eman->has_weather_num(6)) {
				have.insert("cloudy");
			}
			if (eman->has_weather_num(5)) {
				have.insert("overcast");
			}
			std::string got;
			for (const auto& h : have) {
				got += h + " ";
			}
			expect(have == want, "weather set " + rest, got.empty() ? "none" : got);
		} else if (cmd == "expect-weather-refused") {
			// With cheats off, the cheat weather and time do nothing: they return false and change nothing.
			// (The throwaway config of the run is written, as for any cheat switch.)
			cheat.set_enabled(false);
			const bool  weather = Cheat_weather::start(Cheat_weather::Kind::fog, 1);
			const bool  stopped = Cheat_weather::stop();
			Game_clock* clk     = gwin->get_clock();
			const int   hour    = clk->get_hour();
			const bool  timed   = Cheat_weather::set_time((hour + 5) % 24, 0);
			const bool  same    = clk->get_hour() == hour;
			cheat.set_enabled(true);
			Shaded_weather_input in;
			gwin->get_effects()->get_shaded_weather(in);
			expect(!weather && !stopped && !timed && same && !in.fog, "cheats off: no weather, no time change",
				   std::string(weather ? "weather " : "") + (timed ? "time " : "") + (in.fog ? "fog" : ""));
		} else if (cmd == "expect-flag") {
			int         num = 0;
			std::string onoff;
			args >> num >> onoff;
			const bool value = gwin->get_usecode()->get_global_flag_bool(num);
			expect(value == (onoff == "on"), "global flag " + rest, value ? "on" : "off");
		} else if (cmd == "expect-npc") {
			int         num = -1;
			std::string want;
			args >> num >> want;
			const Actor*      npc = gwin->get_npc(num);
			const std::string got = !npc ? "<missing>" : npc->is_dead() ? "dead" : "alive";
			expect(got == want, "npc " + rest, got);
		} else if (cmd == "expect-npc-schedule") {
			// expect-npc-schedule NPC current: the NPC follows its schedule for this time of day (or is walking to it).
			int num = -1;
			args >> num;
			Actor*           npc   = gwin->get_npc(num);
			Schedule_change* sched = npc ? npc->find_schedule_at_time(gwin->get_clock()->get_hour() / 3) : nullptr;
			const int        type  = npc ? npc->get_schedule_type() : -1;
			expect(sched && (type == sched->get_type() || type == Schedule::walk_to_schedule), "npc schedule " + rest,
				   sched ? "type " + std::to_string(type) : "no schedule");
		} else if (cmd == "expect-npc-home") {
			// expect-npc-home NPC TILES: the NPC is within TILES of the spot its schedule gives for this time of day.
			int num   = -1;
			int tiles = 0;
			args >> num >> tiles;
			Actor*           npc   = gwin->get_npc(num);
			Schedule_change* sched = npc ? npc->find_schedule_at_time(gwin->get_clock()->get_hour() / 3) : nullptr;
			const bool       ok    = sched && npc->get_chunk() && npc->get_tile().distance(sched->get_pos()) <= tiles;
			expect(ok, "npc home " + rest,
				   !sched             ? "no schedule"
				   : npc->get_chunk() ? std::to_string(npc->get_tile().distance(sched->get_pos())) + " tiles from "
												+ std::to_string(sched->get_pos().tx) + "," + std::to_string(sched->get_pos().ty)
									  : "not on the map");
		} else if (cmd == "expect-npc-listed") {
			// expect-npc-listed NUM TEXT: the cheat window's NPC list shows exactly TEXT for NPC NUM.
			int num = -1;
			args >> num;
			std::string want;
			std::getline(args >> std::ws, want);
			const std::string got = Mui_cheat_window::npc_list_name(gwin->get_npc(num));
			expect(got == want, "npc listed " + rest, got);
		} else if (cmd == "expect-npc-list-names") {
			// Every NPC is listed under its own stored name, plus " (unused)" for exactly the free slots; nothing is empty.
			int         bad    = 0;
			int         tagged = 0;
			std::string first;
			for (int i = 0; i < gwin->get_num_npcs(); i++) {
				const Actor* a = gwin->get_npc(i);
				if (!a) {
					continue;
				}
				const std::string got  = Mui_cheat_window::npc_list_name(a);
				const std::string name = a->get_npc_name();
				const bool        tag  = got.size() > name.size();
				tagged += tag ? 1 : 0;
				if (name.empty() || got.compare(0, name.size(), name) != 0
					|| tag != Npc_slot_is_free(name, a->get_schedules() ? a->get_schedules()->size() : 0, a->is_unused())) {
					bad++;
					if (first.empty()) {
						first = std::to_string(i) + " '" + got + "'";
					}
				}
			}
			expect(bad == 0, "every NPC listed under its stored name, free slots tagged", std::to_string(bad) + " bad " + first);
		} else if (cmd == "npc-to-avatar") {
			// npc-to-avatar NPC DX DY: put NPC N DX, DY tiles from the Avatar (a test helper).
			int num = -1;
			int dx  = 0;
			int dy  = 0;
			args >> num >> dx >> dy;
			Actor*       npc = gwin->get_npc(num);
			const Actor* av  = gwin->get_main_actor();
			if (!npc || !av) {
				expect(false, cmd + " " + rest, "<missing>");
			} else {
				npc->move(av->get_tile() + Tile_coord(dx, dy, 0));
			}
		} else if (cmd == "expect-health-bar") {
			// expect-health-bar NPC yes|no: paint the whole window as the option stands and again with the bars
			// forced off (the option is put back) and compare the pixels of the bar's place over NPC N. yes: they
			// differ and the left part of the bar is the green pixel; no: they are identical. The NPC must be on screen.
			int         num = -1;
			std::string want;
			args >> num >> want;
			Actor* npc = gwin->get_npc(num);
			if (!npc || !npc->get_chunk()) {
				expect(false, cmd + " " + rest, "<missing>");
			} else {
				const bool     saved      = Combat::health_bars;
				Shape_manager* sman       = Shape_manager::get_instance();
				const int      green      = sman->get_special_pixel(POISON_PIXEL);
				const int      max_health = npc->get_property(static_cast<int>(Actor::strength));
				const int      health     = npc->get_property(static_cast<int>(Actor::health));
				const TileRect shape      = gwin->get_shape_rect(npc);
				const auto     bar        = Health_bar_place(health, max_health, shape.x, shape.y, shape.w);
				// With the Relit lighting the bars go on its effects layer (above the light, out of the G-buffer);
				// otherwise they are in the window's own buffer.
				Image_buffer8* const fx_layer = gwin->get_win()->get_fx_buffer();
				Image_buffer8* const world    = gwin->get_win()->get_ib8();
				const auto           snap     = [&](Image_buffer8* ib, std::vector<int>& out) {
                    out.clear();
                    for (int y = bar.edge.y; y < bar.edge.y + bar.edge.h; y++) {
                        for (int x = bar.edge.x; x < bar.edge.x + bar.edge.w; x++) {
                            out.push_back(ib->get_pixel8(x, y));
                        }
                    }
                    const bool seen = bar.left.w > 0;
                    out.push_back(seen ? ib->get_pixel8(bar.left.x, bar.left.y) : -1);
				};
				Image_buffer8* const shown_in = fx_layer ? fx_layer : world;
				std::vector<int>     off;
				std::vector<int>     on;
				std::vector<int>     world_off;
				std::vector<int>     world_on;
				gwin->set_all_dirty();
				gwin->paint();
				snap(shown_in, on);    // As the option stands.
				snap(world, world_on);
				Combat::health_bars = false;
				gwin->set_all_dirty();
				gwin->paint();
				snap(shown_in, off);
				snap(world, world_off);
				Combat::health_bars = saved;
				gwin->set_all_dirty();
				gwin->paint();
				const bool on_screen = bar.edge.x >= 0 && bar.edge.y >= 0 && bar.edge.x + bar.edge.w <= gwin->get_width()
									   && bar.edge.y + bar.edge.h <= gwin->get_height();
				const bool differs = off != on;
				// Relit: the world buffer (the G-buffer's colour plane) must be the same with the bars on or off.
				const bool world_clean = !fx_layer || world_on == world_off;
				if (want == "yes") {
					const bool shown = on_screen && Health_bar_wanted(health, max_health) && differs && world_clean
									   && (bar.left.w == 0 || on.back() == green);
					expect(shown, "health bar over npc " + rest,
						   std::string(on_screen ? "" : "off screen, ")
								   + (differs ? (world_clean ? "drawn" : "drawn into the world buffer") : "nothing drawn"));
				} else {
					expect(on_screen && !differs, "no health bar over npc " + rest,
						   std::string(on_screen ? "" : "off screen, ") + (differs ? "a bar was drawn" : "none"));
				}
			}
		} else if (cmd == "expect-npc-near-avatar") {
			// On the Avatar's map and at most TILES tiles away.
			int num   = -1;
			int tiles = 0;
			args >> num >> tiles;
			const Actor* npc = gwin->get_npc(num);
			const Actor* av  = gwin->get_main_actor();
			std::string  got = "<missing>";
			bool         ok  = false;
			if (npc && av && npc->get_chunk() && av->get_chunk()) {
				const int dist = npc->distance(av);
				ok             = npc->get_map_num() == av->get_map_num() && dist <= tiles;
				got            = std::to_string(dist) + " tiles, map " + std::to_string(npc->get_map_num());
			} else if (npc) {
				got = "not on the map";
			}
			expect(ok, "npc near avatar " + rest, got);
		} else if (cmd == "set-flag") {
			// set-flag N on|off: set a global flag (a test helper).
			int         num = 0;
			std::string onoff;
			args >> num >> onoff;
			gwin->get_usecode()->set_global_flag(num, onoff == "on");
		} else if (cmd == "set-npc-flag") {
			// set-npc-flag NPC FLAG on|off: set an object flag of an NPC (a test helper).
			int         npc = -1;
			int         flg = 0;
			std::string onoff;
			args >> npc >> flg >> onoff;
			Actor* a = gwin->get_npc(npc);
			if (!a) {
				expect(false, "set-npc-flag " + rest, "no such NPC");
			} else if (onoff == "on") {
				a->set_flag(flg);
			} else {
				a->clear_flag(flg);
			}
		} else if (cmd == "set-npc-prop" || cmd == "expect-npc-prop") {
			// set-npc-prop NPC PROP VALUE / expect-npc-prop NPC PROP VALUE: an NPC's stat (Actor::strength is 0, and so on).
			int num   = -1;
			int prop  = 0;
			int value = 0;
			args >> num >> prop >> value;
			Actor* a = gwin->get_npc(num);
			if (!a) {
				expect(false, cmd + " " + rest, "no such NPC");
			} else if (cmd == "set-npc-prop") {
				a->set_property(prop, value);
			} else {
				const int got = a->get_property(prop);
				expect(got == value, cmd + " " + rest, std::to_string(got));
			}
		} else if (cmd == "expect-npc-flag") {
			// expect-npc-flag NPC FLAG on|off: an object flag of an NPC.
			int         num = -1;
			int         flg = 0;
			std::string onoff;
			args >> num >> flg >> onoff;
			const Actor* a = gwin->get_npc(num);
			expect(a && a->get_flag(flg) == (onoff == "on"), cmd + " " + rest,
				   !a                 ? "no such NPC"
				   : a->get_flag(flg) ? "on"
									  : "off");
		} else if (cmd == "expect-npc-skin") {
			// expect-npc-skin NPC N: the skin colour of an NPC (the Avatar's one is saved with its stats).
			int num  = -1;
			int skin = 0;
			args >> num >> skin;
			const Actor* a = gwin->get_npc(num);
			expect(a && a->get_skin_color() == skin, cmd + " " + rest, a ? std::to_string(a->get_skin_color()) : "no such NPC");
		} else if (cmd == "npc-roundtrip") {
			// npc-roundtrip NPC: write the NPC's npc.dat record to memory and read it back, as a save and a load do.
			int num = -1;
			args >> num;
			Actor* a = gwin->get_npc(num);
			if (!a) {
				expect(false, cmd + " " + rest, "no such NPC");
			} else {
				std::vector<unsigned char> mem(8192);
				OBufferDataSpan            out(mem.data(), mem.size());
				a->write(&out);
				IBufferDataView in(mem.data(), out.getPos());
				bool            fix_unused = false;
				a->read(&in, num, false, fix_unused);
			}
		} else if (cmd == "set-npc-stat" || cmd == "expect-npc-stat") {
			// set-npc-stat NPC STAT N: set a stat as the cheat screens do (Actor::set_property).
			// expect-npc-stat NPC STAT N: the stat holds N. STAT is strength, dexterity, intelligence, health,
			// combat, mana, magic or food. Test helpers.
			int         npc = -1;
			std::string stat;
			int         val = 0;
			args >> npc >> stat >> val;
			static const std::pair<const char*, Actor::Item_properties> stats[] = {
					{    "strength",     Actor::strength},
                    {   "dexterity",    Actor::dexterity},
                    {"intelligence", Actor::intelligence},
					{      "health",       Actor::health},
                    {      "combat",       Actor::combat},
                    {        "mana",         Actor::mana},
					{       "magic",        Actor::magic},
                    {        "food",   Actor::food_level},
			};
			Actor* a    = gwin->get_npc(npc);
			int    prop = -1;
			for (const auto& s : stats) {
				if (stat == s.first) {
					prop = s.second;
				}
			}
			if (!a || prop < 0) {
				expect(false, cmd + " " + rest, a ? "no such stat" : "no such NPC");
			} else if (cmd == "set-npc-stat") {
				a->set_property(prop, val);
			} else {
				expect(a->get_property(prop) == val, "npc stat " + rest, std::to_string(a->get_property(prop)));
			}
		} else if (cmd == "shape-past-end") {
			// shape-past-end NPC: a shape number past the end of shapes.vga (a damaged save names one) must give no
			// picture and no frames, and an NPC with that shape can be moved and drawn without a crash.
			int num = -1;
			args >> num;
			Actor* a = gwin->get_npc(num);
			if (!a) {
				expect(false, cmd + " " + rest, "no such NPC");
			} else {
				Shape_manager* sman = Shape_manager::get_instance();
				const int      past = sman->get_shapes().get_num_shapes() + 5;
				const ShapeID  sid(past, 0);
				expect(sid.get_shape() == nullptr, cmd + " picture", "a picture");
				expect(sman->get_shapes().get_num_frames(past) == 0, cmd + " frames", "frames");
				// A flat shape keeps frames 0-31 only, so frame N + 32 of it is frame N, which the shape cache may
				// already hold a pointer to. Ask for every one of both, then use the first pointers (AddressSanitizer
				// reports a freed one).
				std::vector<const Shape_frame*> first;
				for (int shape = 0; shape < past; shape++) {
					for (int frame = 0; frame < 32; frame++) {
						first.push_back(ShapeID(shape, frame).get_shape());
					}
				}
				for (int shape = 0; shape < past; shape++) {
					for (int frame = 0; frame < 32; frame++) {
						ShapeID(shape, frame + 32).get_shape();
					}
				}
				int widest = 0;
				for (const Shape_frame* f : first) {
					if (f) {
						widest = std::max(widest, f->get_width());
					}
				}
				expect(widest > 0, cmd + " frames past 31", "no frame has a width");
				const int  old  = a->get_shapenum();
				const auto tile = a->get_tile();
				a->set_shape(past);
				a->move(tile);
				a->set_shape(old);
				a->move(tile);
			}
		} else if (cmd == "season-update") {
			// season-update: work the season state out now (the clock does it once a game minute); nothing while off.
			if (Season_system::wanted()) {
				Season_system::get().update();
			}
		} else if (cmd == "expect-season") {
			// expect-season spring|summer|autumn|winter|none, expect-climate-season ... : the calendar's season and the season
			// of the Avatar's place at the last update (none while the option is off or has no data).
			const bool           on = Season_system::wanted() && Season_system::get().active();
			const Seasons::State st = on ? Season_system::get().state() : Seasons::State();
			expect(on, "seasons on", on ? "on" : "off");
			expect(Seasons::Season_name(st.season) == rest, "season " + rest, Seasons::Season_name(st.season));
		} else if (cmd == "expect-climate-season") {
			const bool           on = Season_system::wanted() && Season_system::get().active();
			const Seasons::State st = on ? Season_system::get().state() : Seasons::State();
			expect(on, "seasons on", on ? "on" : "off");
			expect(Seasons::Season_name(st.climate_season) == rest, "climate season " + rest,
				   Seasons::Season_name(st.climate_season));
		} else if (cmd == "expect-season-temp") {
			// expect-season-temp LOW HIGH: the temperature (Celsius) at the last update is within LOW..HIGH.
			float lo = 0, hi = 0;
			args >> lo >> hi;
			const float t = Season_system::wanted() ? Season_system::get().state().temperature : 0.0f;
			expect(t >= lo && t <= hi, "season temperature " + rest, std::to_string(t));
		} else if (cmd == "expect-season-day") {
			// expect-season-day N: the day of the year at the last update.
			int want = -1;
			args >> want;
			const int got = Season_system::wanted() ? Season_system::get().state().day_of_year : -1;
			expect(got == want, "day of year " + rest, std::to_string(got));
		} else if (cmd == "expect-season-grade") {
			// expect-season-grade none | NAME STRENGTH: the colour look the seasons handed to Lut_look at the last update.
			std::istringstream a(rest);
			std::string        name;
			int                strength = 0;
			a >> name >> strength;
			const Seasons::Look l  = Season_system::wanted() ? Season_system::get().look() : Seasons::Look();
			const bool          ok = name == "none" ? l.name.empty() : (l.name == name && l.strength == strength);
			expect(ok, "season grade " + rest, l.name.empty() ? "none" : l.name + " " + std::to_string(l.strength));
		} else if (cmd == "expect-lut-name") {
			// expect-lut-name none | NAME STRENGTH: the colour look in force (the player's, else the season's).
			std::istringstream a(rest);
			std::string        name;
			int                strength = 0;
			a >> name >> strength;
			const Lut_look& l  = Lut_look::get();
			const bool      ok = name == "none" ? l.get_name() == "none" : (l.get_name() == name && l.get_strength() == strength);
			expect(ok, "lut look " + rest, l.get_name() + " " + std::to_string(l.get_strength()));
		} else if (cmd == "expect-weather-season") {
			// expect-weather-season none | SEASON: the weather state's season (Environment::weather), the API weather marks read.
			const auto&       ws  = Environment::get().weather();
			const std::string got = ws.season < 0 ? "none" : Seasons::Season_name(static_cast<Seasons::Season>(ws.season));
			expect(got == rest, "weather season " + rest, got);
		} else if (cmd == "expect-season-updates") {
			// expect-season-updates zero|nonzero: the season states worked out since the game started (0 while off).
			const long got = Season_system::wanted() ? Season_system::get().updates() : 0;
			expect((rest == "zero") == (got == 0), "season updates " + rest, std::to_string(got));
		} else if (cmd == "set-day") {
			// set-day N: move the game clock to day N (a test helper).
			int day = 0;
			args >> day;
			gwin->get_clock()->set_day(day);
		} else if (cmd == "codex-reload") {
			// Read codex.txt and the saved counters again (after set-config of config/gameplay/codex/enabled).
			Codex_log::get_instance().load();
			Item_tip::refresh_config();
			std::cout << "MUI-TEST info codex active=" << (Codex_log::active() ? 1 : 0) << std::endl;
		} else if (cmd == "codex-note") {
			// codex-note met SHAPE | kill SHAPE | open SHAPE FRAME QUALITY | gold SHAPE N: a hook as the game calls it.
			std::string what;
			int         a = 0;
			int         b = 0;
			int         c = 0;
			args >> what >> a >> b >> c;
			auto& counters = Codex_log::get_instance().counters();
			if (!Codex_log::active()) {
				// The hooks do nothing while the codex is off: say so instead of counting.
				Codex_log::on_book(a, b, c);
				Codex_log::on_items_removed(a, b);
			} else if (what == "met") {
				counters.note_met(a);
			} else if (what == "kill") {
				counters.note_killed(a);
			} else if (what == "open") {
				Codex_log::on_book(a, b, c);
			} else if (what == "gold") {
				Codex_log::on_items_removed(a, b);
			} else {
				expect(false, "codex-note " + rest, "unknown counter");
			}
		} else if (cmd == "codex-target" || cmd == "codex-kill") {
			// codex-target NPC | codex-kill NPC: the NPC picks the Avatar as its target, or dies to the Avatar,
			// through the engine's own hooks (Actor::set_target and Actor::die).
			int num = -1;
			args >> num;
			Actor* npc = gwin->get_npc(num);
			if (!npc || !gwin->get_main_actor()) {
				expect(false, cmd + " " + rest, "no such NPC");
			} else if (cmd == "codex-target") {
				npc->set_target(gwin->get_main_actor(), false);
			} else {
				npc->die(gwin->get_main_actor());
			}
		} else if (cmd == "codex-write") {
			Codex_log::get_instance().write();
		} else if (cmd == "codex-dump") {
			std::cout << "MUI-TEST info codex-counters " << Codex_log::get_instance().counters().to_text() << std::endl;
		} else {
			more_commands_3 = true;
		}
		if (!more_commands_3) {
		} else if (cmd == "expect-npc-shape") {
			// expect-npc-shape NPC SHAPE
			int num   = -1;
			int shape = -1;
			args >> num >> shape;
			const Actor* npc = gwin->get_npc(num);
			expect(npc && npc->get_shapenum() == shape, "npc shape " + rest,
				   npc ? std::to_string(npc->get_shapenum()) : "<missing>");
		} else if (cmd == "expect-codex-counter") {
			// expect-codex-counter met SHAPE 0|1 | kill SHAPE N | open SHAPE FRAME QUALITY N | gold N | kills N
			std::string what;
			args >> what;
			const auto& cnt  = Codex_log::get_instance().counters();
			long        got  = -1;
			long        want = 0;
			if (what == "met") {
				int shape = 0;
				args >> shape >> want;
				got = cnt.met(shape) ? 1 : 0;
			} else if (what == "kill") {
				int shape = 0;
				args >> shape >> want;
				got = cnt.killed(shape);
			} else if (what == "open") {
				int shape = 0;
				int frame = 0;
				int qual  = 0;
				args >> shape >> frame >> qual >> want;
				got = cnt.opened(shape, frame, qual);
			} else if (what == "gold") {
				args >> want;
				got = cnt.gold_spent();
			} else if (what == "kills") {
				args >> want;
				got = cnt.total_killed();
			}
			expect(got == want, "codex counter " + rest, std::to_string(got));
		} else if (cmd == "expect-codex-file") {
			// expect-codex-file yes|no: <GAMEDAT>/codex.txt exists (written only when something was counted).
			const bool has = U7exists(GAMEDAT_CODEX);
			expect(has == (rest == "yes"), "codex file " + rest, has ? "yes" : "no");
		} else if (cmd == "section") {
			// section N: switch the open Quest Journal to Quests (0), Bestiary (1), Library (2) or Journey (3).
			if (auto* qw = dynamic_cast<Mui_quest_window*>(win)) {
				qw->set_section(std::atoi(rest.c_str()));
			} else {
				expect(false, "section " + rest, "no Quest Journal");
			}
		} else if (cmd == "expect-section") {
			auto*     qw  = dynamic_cast<Mui_quest_window*>(win);
			const int got = qw ? qw->section() : -1;
			expect(got == std::atoi(rest.c_str()), "section " + rest, std::to_string(got));
		} else if (cmd == "expect-codex-count") {
			// Entries listed by the open Bestiary or Library section.
			auto*     qw  = dynamic_cast<Mui_quest_window*>(win);
			const int got = qw ? qw->codex_shown_count() : -2;
			expect(got == std::atoi(rest.c_str()), "codex count " + rest, std::to_string(got));
		} else if (cmd == "codex-select") {
			auto* qw = dynamic_cast<Mui_quest_window*>(win);
			expect(qw && qw->codex_select(rest), "codex select " + rest, qw ? "no such entry shown" : "no Quest Journal");
		} else if (cmd == "expect-codex-selected") {
			auto*             qw  = dynamic_cast<Mui_quest_window*>(win);
			const std::string got = qw ? qw->codex_selected_id() : "no Quest Journal";
			expect(got == rest, "codex selected " + rest, got);
		} else if (cmd == "expect-codex-detail") {
			// expect-codex-detail TEXT: the selected entry (or the journey page) contains TEXT.
			auto*             qw  = dynamic_cast<Mui_quest_window*>(win);
			const std::string got = qw ? qw->codex_dump() : "no Quest Journal";
			expect(got.find(rest) != std::string::npos, "codex detail has " + rest, got);
		} else if (cmd == "expect-codex-detail-lacks") {
			auto*             qw  = dynamic_cast<Mui_quest_window*>(win);
			const std::string got = qw ? qw->codex_dump() : "no Quest Journal";
			expect(got.find(rest) == std::string::npos, "codex detail lacks " + rest, got);
		} else if (cmd == "text-effect-unplaced") {
			// text-effect-unplaced SHAPE: a text effect for an item that is not on the map (no chunk). Its position must
			// start at zero; it used to read its own uninitialised position (a garbage rectangle).
			int shape = 0;
			args >> shape;
			auto       obj = gwin->get_map()->create_ireg_object(shape, 0);
			const auto te = std::make_unique<Text_effect>("test", obj.get(), gwin);    // On the heap, which AddressSanitizer fills.
			const auto r  = te->get_pos();
			expect(r.x == 0 && r.y == 0 && r.w == 0 && r.h == 0, "text effect of an unplaced item starts at zero",
				   std::to_string(r.x) + "," + std::to_string(r.y) + "," + std::to_string(r.w) + "," + std::to_string(r.h));
		} else if (cmd == "expect-text-effect-ticks") {
			// expect-text-effect-ticks CHARS TICKS: a floating text of CHARS characters, made now with the current
			// config/gameplay/text_effect_duration, stays up TICKS ticks (10 with the key at 100 or absent: stock).
			int chars = 0;
			int want  = 0;
			args >> chars >> want;
			const auto te  = std::make_unique<Text_effect>(std::string(chars, 'a'), 0, 0, gwin);
			const int  got = te->get_end_ticks();
			expect(got == want, "text effect of " + std::to_string(chars) + " characters stays " + std::to_string(want) + " ticks",
				   std::to_string(got));
		} else if (cmd == "expect-collapse-caladin") {
			// expect-collapse-caladin: Caladin's retail line (fn 0x43F) has CR/LF and tabs inside the sentence; the
			// conversation text turns the run into one space (fix/conversation-crlf-collapse).
			std::string line = "We found evidence among the Goblins. Documents signed by\r\n\t\t\t\t\t\t\tthe traitor!";
			Collapse_linebreak_indent(line);
			expect(line == "We found evidence among the Goblins. Documents signed by the traitor!",
				   "Caladin's line has no hard break", line);
		} else if (cmd == "tip-item") {
			// tip-item SHAPE FRAME QUALITY: what the rich tooltip says for a new item of that kind (one line each, "|" between).
			int shape = 0;
			int frame = 0;
			int qual  = 0;
			args >> shape >> frame >> qual;
			auto obj = gwin->get_map()->create_ireg_object(shape, frame);
			obj->set_quality(qual);
			std::string joined;
			for (const auto& l : Item_tip::lines_for_object(obj.get())) {
				joined += joined.empty() ? "" : "|";
				joined += l;
			}
			std::cout << "MUI-TEST info tip " << joined << std::endl;
			st.tip_last = joined;
		} else if (cmd == "tip-npc") {
			int num = -1;
			args >> num;
			std::string joined;
			for (const auto& l : Item_tip::lines_for_object(gwin->get_npc(num))) {
				joined += joined.empty() ? "" : "|";
				joined += l;
			}
			std::cout << "MUI-TEST info tip " << joined << std::endl;
			st.tip_last = joined;
		} else if (cmd == "expect-tip") {
			// expect-tip TEXT (the whole line set of the last tip-item or tip-npc, "|" between lines) or "none".
			expect(rest == "none" ? st.tip_last.empty() : st.tip_last == rest, "tip " + rest, st.tip_last);
		} else if (cmd == "expect-tip-has") {
			expect(st.tip_last.find(rest) != std::string::npos, "tip has " + rest, st.tip_last);
		} else if (cmd == "tip-show") {
			// tip-show NPC: show the tooltip layer for an NPC at the middle of the screen, as a hover would.
			int num = -1;
			args >> num;
			Game_object* obj = gwin->get_npc(num);
			if (obj && Item_tip::enabled()) {
				const bool ok = Item_tip::show_object_now(obj, 200, 200);
				expect(ok && Item_tip::visible(), "tip show " + rest, Item_tip::shown_text());
			} else {
				expect(false, "tip show " + rest, "no NPC or tooltips off");
			}
		} else if (cmd == "tip-hide") {
			Item_tip::hide();
		} else if (cmd == "expect-tip-visible") {
			expect(Item_tip::visible() == (rest == "yes"), "tip visible " + rest, Item_tip::visible() ? "yes" : "no");
		} else if (cmd == "quest-eval") {
			// Evaluate the quests now instead of waiting for the clock.
			Quest_log::get_instance().evaluate();
		} else if (cmd == "expect-quest") {
			// expect-quest ID unknown|known|started|completed|failed
			std::string qid;
			std::string want;
			args >> qid >> want;
			const std::string got = quest_status_name(Quest_log::get_instance().get_state().status(qid));
			expect(got == want, "quest " + rest, got);
		} else if (cmd == "expect-quest-day") {
			// expect-quest-day ID N: the day a quest last changed (-1 = blank).
			std::string qid;
			int         want = 0;
			args >> qid >> want;
			const auto* e   = Quest_log::get_instance().get_state().find(qid);
			const int   got = e ? e->day : -2;
			expect(got == want, "quest day " + rest, std::to_string(got));
		} else if (cmd == "expect-quest-hint") {
			// expect-quest-hint ID TIER TEXT|<none>: the text of Hint 1, Hint 2 or the Solution (TIER 1-3)
			// Quest_log has for the quest's stage now, revealed or not.
			std::string qid;
			int         tier = 0;
			args >> qid >> tier;
			std::string want;
			std::getline(args, want);
			const auto wb        = want.find_first_not_of(' ');
			want                 = wb == std::string::npos ? std::string() : want.substr(wb);
			auto&            ql  = Quest_log::get_instance();
			const Quest_def* def = ql.get_defs().find(qid);
			std::string      texts[Quest_hints::tier_total];
			if (def && tier >= 1 && tier <= Quest_hints::tier_total) {
				ql.hints_for(*def, texts);
			}
			const std::string& got = tier >= 1 && tier <= Quest_hints::tier_total ? texts[tier - 1] : std::string();
			expect((got.empty() ? std::string("<none>") : got) == want,
				   "quest hint " + qid + " " + std::to_string(tier) + " = " + want, got.empty() ? "<none>" : got);
		} else if (cmd == "expect-quest-hint-stage") {
			// expect-quest-hint-stage ID RANK: the stage rank of the hints now (-1 = none; 0 known, 1 started, 1+N step N).
			std::string qid;
			int         want = 0;
			args >> qid >> want;
			auto&            ql  = Quest_log::get_instance();
			const Quest_def* def = ql.get_defs().find(qid);
			std::string      texts[Quest_hints::tier_total];
			const int        got = def ? ql.hints_for(*def, texts) : -2;
			expect(got == want, "quest hint stage " + qid + " = " + std::to_string(want), std::to_string(got));
		} else if (cmd == "expect-quest-hint-revealed") {
			// expect-quest-hint-revealed ID TIER yes|no: the player revealed that hint at the quest's stage now.
			std::string qid;
			int         tier = 0;
			std::string want;
			args >> qid >> tier >> want;
			auto&            ql  = Quest_log::get_instance();
			const Quest_def* def = ql.get_defs().find(qid);
			std::string      texts[Quest_hints::tier_total];
			const int        rank = def ? ql.hints_for(*def, texts) : -1;
			const bool       got  = def && rank >= 0 && ql.hint_revealed(*def, rank, tier - 1);
			expect(got == (want == "yes"), "quest hint revealed " + qid + " " + std::to_string(tier) + " " + want,
				   got ? "yes" : "no");
		} else if (cmd == "expect-quest-window-hint") {
			// expect-quest-window-hint TIER TEXT|<none>|<hidden>|<locked>: the Quest Journal's entry for the selected quest.
			auto* qw   = dynamic_cast<Mui_quest_window*>(win);
			int   tier = 0;
			args >> tier;
			std::string want;
			std::getline(args, want);
			const auto wb         = want.find_first_not_of(' ');
			want                  = wb == std::string::npos ? std::string() : want.substr(wb);
			const std::string got = qw ? qw->selected_hint(tier - 1) : "no Quest Journal";
			expect(got == want, "quest window hint " + std::to_string(tier) + " " + want, got);
		} else if (cmd == "quest-dump") {
			// Evaluate, then print every quest of the file: id, state, day.
			auto& ql = Quest_log::get_instance();
			ql.evaluate();
			int n = 0;
			for (const auto& d : ql.get_defs().quests()) {
				const auto* e = ql.get_state().find(d.id);
				std::cout << "MUI-TEST info quest " << d.id << " " << quest_status_name(e ? e->state : Quest_status::unknown)
						  << " day " << (e ? e->day : -1) << std::endl;
				n++;
			}
			std::cout << "MUI-TEST info quests " << n << std::endl;
		} else if (cmd == "expect-quest-count") {
			// Quests listed by the open Quest Journal (after its filters);
			// with none open, the quests the Avatar knows.
			int want = 0;
			args >> want;
			int got = 0;
			if (auto* qw = dynamic_cast<Mui_quest_window*>(win)) {
				got = qw->shown_count();
			} else {
				for (const auto& e : Quest_log::get_instance().get_state().entries()) {
					got += e.state != Quest_status::unknown ? 1 : 0;
				}
			}
			expect(got == want, "quest count " + rest, std::to_string(got));
		} else if (cmd == "expect-quest-selected") {
			auto*             qw  = dynamic_cast<Mui_quest_window*>(win);
			const std::string got = qw ? qw->selected_id() : "no Quest Journal";
			expect(got == rest, "quest selected " + rest, got);
		} else if (cmd == "select-quest") {
			// By title, in the list as it is now.
			auto* qw = dynamic_cast<Mui_quest_window*>(win);
			if (!qw || !qw->select_by_title(rest)) {
				expect(false, "select-quest " + rest, qw ? "no such quest listed" : "no Quest Journal");
			}
		} else if (cmd == "expect-gflag") {
			// A named global flag (flag tables of the game and the mod).
			std::string name;
			std::string onoff;
			args >> name >> onoff;
			const int num = Game_doctor::get().flag_number(name);
			if (num < 0) {
				expect(false, "gflag " + rest, "unknown flag name");
			} else {
				const bool value = gwin->get_usecode()->get_global_flag_bool(num);
				expect(value == (onoff == "on"), "gflag " + rest, value ? "on" : "off");
			}
		} else if (cmd == "expect-undo") {
			size_t want = 0;
			args >> want;
			const size_t got = Game_doctor::get().undo_depth();
			expect(got == want, "undo depth " + rest, std::to_string(got));
		} else if (cmd == "expect-file") {
			expect(file_exists(rest), "file " + rest, "missing");
		} else if (cmd == "key-action") {
			// Run a key action by name, also one no key is bound to.
			ActionFunc fn = GetExultAction(rest);
			if (!fn) {
				expect(false, "key-action " + rest, "unknown action");
			} else {
				st.log_open             = true;
				static const int none[] = {0, 0, 0, 0};
				fn(none);
				st.log_open = false;
			}
		} else if (cmd == "escape-classic") {
			st.escape_classic = true;
		} else if (cmd == "save-game") {
			int         num = 0;
			std::string name;
			args >> num;
			std::getline(args, name);
			const auto nb = name.find_first_not_of(' ');
			name          = nb == std::string::npos ? std::string() : name.substr(nb);
			gwin->write();
			gwin->save_gamedat(num, name.c_str());
		} else if (cmd == "play-time") {
			uint32 secs = 0;
			args >> secs;
			gwin->set_play_seconds(secs);
		} else if (cmd == "save-compression") {
			// 0 = Flex saves, 1-2 = zip (when built with zip support).
			args >> save_compression;
		} else if (cmd == "note-saves") {
			st.saves_noted = count_saves();
		} else if (cmd == "expect-saves-plus") {
			// expect-saves-plus N: N more save files than at the last note-saves.
			int want = 0;
			args >> want;
			const int got = count_saves() - st.saves_noted;
			expect(got == want, "saves plus " + std::to_string(want), std::to_string(got));
		} else if (cmd == "expect-save-named") {
			// expect-save-named TEXT: some numbered save has TEXT in its name.
			bool found = false;
			for (int num = 0; num < 200 && !found; num++) {
				char*                       name    = nullptr;
				SaveGame_Details*           details = nullptr;
				SaveGame_Party*             party   = nullptr;
				std::unique_ptr<Shape_file> shot;
				try {
					if (gwin->get_saveinfo(num, name, shot, details, party) && name) {
						found = std::string(name).find(rest) != std::string::npos;
					}
				} catch (const exult_exception&) {
				}
				delete[] name;
				delete details;
				delete[] party;
			}
			expect(found, "save named *" + rest + "*", found ? "found" : "none");
		} else if (cmd == "expect-saves") {
			int want = 0;
			args >> want;
			const int got = count_saves();
			expect(got == want, "saves " + std::to_string(want), std::to_string(got));
			if (auto* log = dynamic_cast<Mui_journey_window*>(win)) {
				expect(log->saves_count() == want, "journey saves " + std::to_string(want), std::to_string(log->saves_count()));
			}
		} else if (cmd == "expect-visible") {
			int want = 0;
			args >> want;
			auto* log = dynamic_cast<Mui_journey_window*>(win);
			expect(log && log->visible_count() == want, "journey visible " + std::to_string(want),
				   log ? std::to_string(log->visible_count()) : "no Journey Log");
		} else if (cmd == "expect-rows-clean") {
			// Every row (card) of the open Save / Load kept its thumbnail and text inside itself, none overlapping.
			auto*             log = dynamic_cast<Mui_journey_window*>(win);
			int               n   = 0;
			const std::string got = log ? log->check_rows_clean(n) : "no Journey Log";
			expect(log && got.empty() && n > 0, "journey rows clean", got.empty() ? std::to_string(n) + " rows" : got);
		} else if (cmd == "expect-journey-columns") {
			// expect-journey-columns MIN MAX: the saves column's share of (saves + details) is MIN..MAX percent.
			int min_pct = 0;
			int max_pct = 100;
			args >> min_pct >> max_pct;
			Mui_widget* l     = win ? win->find("journey.saves") : nullptr;
			Mui_widget* d     = win ? win->find("journey.details") : nullptr;
			const int   share = l && d && l->rect.w + d->rect.w > 0 ? l->rect.w * 100 / (l->rect.w + d->rect.w) : -1;
			expect(share >= min_pct && share <= max_pct,
				   "journey list share " + std::to_string(min_pct) + ".." + std::to_string(max_pct), std::to_string(share));
		} else if (cmd == "expect-card-name") {
			int         index = 0;
			std::string want;
			args >> index;
			std::getline(args, want);
			const auto wb         = want.find_first_not_of(' ');
			want                  = wb == std::string::npos ? std::string() : want.substr(wb);
			auto*             log = dynamic_cast<Mui_journey_window*>(win);
			const std::string got = log ? log->visible_name(index) : "no Journey Log";
			expect(got == want, "journey card " + std::to_string(index) + " = " + want, got);
		} else if (cmd == "select-card") {
			auto* log = dynamic_cast<Mui_journey_window*>(win);
			if (!log || !log->select_by_name(rest)) {
				expect(false, "select-card " + rest, log ? "no such card" : "no Journey Log");
			}
		} else if (cmd == "expect-save-name") {
			// Name stored in a savegame file, read as Newfile_gump does.
			int         num = 0;
			std::string want;
			args >> num;
			std::getline(args, want);
			const auto wb                       = want.find_first_not_of(' ');
			want                                = wb == std::string::npos ? std::string() : want.substr(wb);
			char*                       name    = nullptr;
			SaveGame_Details*           details = nullptr;
			SaveGame_Party*             party   = nullptr;
			std::unique_ptr<Shape_file> shot;
			bool                        readable = false;
			try {
				readable = gwin->get_saveinfo(num, name, shot, details, party);
			} catch (const exult_exception&) {
				readable = false;
			}
			const std::string got = name ? std::string(name) : "<none>";
			delete[] name;
			delete details;
			delete[] party;
			// A name ending in "*" is a prefix (a default name carries the time).
			const bool same = !want.empty() && want.back() == '*' ? got.compare(0, want.size() - 1, want, 0, want.size() - 1) == 0
																  : got == want;
			expect(readable && details != nullptr && same, "save " + std::to_string(num) + " name = " + want,
				   got + (readable ? "" : " (unreadable)"));
		} else if (cmd == "expect-save-play-time") {
			// Play time stored in a savegame: none (not recorded) or at least N s.
			int         num = 0;
			std::string want;
			args >> num >> want;
			char*                       name    = nullptr;
			SaveGame_Details*           details = nullptr;
			SaveGame_Party*             party   = nullptr;
			std::unique_ptr<Shape_file> shot;
			try {
				gwin->get_saveinfo(num, name, shot, details, party);
			} catch (const exult_exception&) {
			}
			const long got = details ? long(details->play_seconds) : -1;
			delete[] name;
			delete details;
			delete[] party;
			const bool ok = want == "none" ? got == 0 : got >= std::atol(want.c_str());
			expect(ok, "save " + std::to_string(num) + " play time " + want, std::to_string(got));
		} else if (cmd == "restore-game") {
			// The calls of Newfile_gump::load().
			int num = 0;
			args >> num;
			gwin->restore_gamedat(num);
			gwin->read();
			std::cout << "MUI-TEST info restored save " << num << std::endl;
		} else if (cmd == "expect-restored") {
			const bool want = rest == "yes";
			expect(st.restored == want, "journey restored " + rest, st.restored ? "yes" : "no");
		} else if (cmd == "dump-gump") {
			// dump-gump PATH [SPEC]: the gump's own layer (palette indices, game pixels) as a
			// binary PGM, for comparing builds without the world behind it. SPEC as Inv_test::gump_of;
			// none: the modal gump on top.
			std::string path;
			std::string spec;
			args >> path >> spec;
			Gump* g = spec.empty() ? static_cast<Gump*>(gump) : Inv_test::gump_of(spec);
			gwin->set_all_dirty();
			gwin->paint();
			const int      layer = g ? g->get_render_layer() : -1;
			Image_buffer8* lb    = layer >= 0 ? static_cast<Image_buffer8*>(gwin->get_win()->get_layer_ibuf(layer)) : nullptr;
			std::ofstream  out(path, std::ios::binary);
			if (!lb || !out) {
				expect(false, "dump-gump " + rest, lb ? "cannot write" : "no gump layer");
			} else {
				const int w = int(lb->get_width());
				const int h = int(lb->get_height());
				out << "P5\n" << w << ' ' << h << "\n255\n";
				for (int y = 0; y < h; y++) {
					out.write(reinterpret_cast<const char*>(lb->get_bits() + y * int(lb->get_line_width())), w);
				}
				std::cout << "MUI-TEST info dump-gump " << path << ' ' << w << 'x' << h << std::endl;
			}
		} else if (cmd == "pad") {
			// pad attach | detach | press B | release B | tap B | axis NAME VALUE | enabled yes|no
			// pad give SHAPE FRAME | object SHAPE FRAME DX DY | monster DX DY | cursor-object
			// pad cursor-mark | avatar-mark | log
			std::string sub;
			args >> sub;
			bool ok = true;
			if (sub == "attach") {
				ok = Controller::Test::attach();
			} else if (sub == "detach") {
				ok = Controller::Test::detach();
			} else if (sub == "press" || sub == "release" || sub == "tap") {
				std::string name;
				args >> name;
				if (sub == "tap") {
					// Held for a few frames, then released by step(); the script waits for it.
					ok           = Controller::Test::tap(name);
					st.next_time = SDL_GetTicks() + 220;
				} else {
					ok = Controller::Test::button(name, sub == "press");
				}
			} else if (sub == "axis") {
				std::string name;
				int         value = 0;
				args >> name >> value;
				ok = Controller::Test::axis(name, value);
			} else if (sub == "enabled") {
				std::string v;
				args >> v;
				Controller::Test::set_enabled(v != "no");
			} else if (sub == "give") {
				int shape = 0;
				int frame = 0;
				args >> shape >> frame;
				ok = Controller::Test::give(shape, frame);
			} else if (sub == "item") {
				int shape = 0;
				int frame = 0;
				args >> shape >> frame;
				ok = Controller::Test::spawn_object_clear(shape, frame);
			} else if (sub == "object") {
				int shape = 0;
				int frame = 0;
				int dx    = 0;
				int dy    = 0;
				args >> shape >> frame >> dx >> dy;
				ok = Controller::Test::spawn_object(shape, frame, dx, dy);
			} else if (sub == "monster") {
				int dx = 0;
				int dy = 0;
				args >> dx >> dy;
				ok = Controller::Test::spawn_monster(dx, dy);
			} else if (sub == "cursor-object") {
				ok = Controller::Test::cursor_to_object();
			} else if (sub == "cursor-avatar") {
				ok = Controller::Test::cursor_to_avatar();
			} else if (sub == "cursor-mark") {
				Controller::Test::mark_cursor();
			} else if (sub == "avatar-mark") {
				Controller::Test::mark_avatar();
			} else if (sub == "bench") {
				int passes = 0;
				args >> passes;
				std::cout << "MUI-TEST info pad-bench tick_us_mean " << Controller::Test::bench_tick(passes) << " passes " << passes
						  << std::endl;
			} else if (sub == "log") {
				std::cout << "MUI-TEST info pad " << Controller::Test::state() << std::endl;
			} else {
				ok = false;
			}
			if (!ok) {
				expect(false, "pad " + rest, "failed");
			}
		} else if (cmd == "info-bindings") {
			// Prints how many key bindings there are and how many are pad keys.
			size_t total = 0;
			size_t pads  = 0;
			if (keybinder) {
				for (const auto& b : keybinder->ListBindings()) {
					total++;
					if (b.key.key >= Controller::pad_key_base && b.key.key < Controller::pad_key_base + Pad_button::Count) {
						pads++;
					}
				}
			}
			std::cout << "MUI-TEST info bindings total " << total << " pad " << pads << std::endl;
		} else if (cmd == "expect-pad") {
			// expect-pad cursor-moved|avatar-moved|object-moved|gumps|lastpad|click|snap|on-target yes|no
			//            expect-pad target INDEX (spawn order)
			std::string what;
			std::string want;
			args >> what >> want;
			bool got = false;
			if (what == "target") {
				const long idx = Controller::Test::target_index();
				expect(idx == std::atol(want.c_str()), "pad target " + want, std::to_string(idx));
			} else {
				if (what == "cursor-moved") {
					got = Controller::Test::cursor_moved();
				} else if (what == "avatar-moved") {
					got = Controller::Test::avatar_moved();
				} else if (what == "object-moved") {
					got = Controller::Test::object_moved();
				} else if (what == "gumps") {
					got = gwin->get_gump_man()->showing_gumps(true);
				} else if (what == "lastpad") {
					got = Controller::last_input_was_pad();
				} else if (what == "on-target") {
					got = Controller::Test::cursor_on_last_target();
				} else if (what == "in-pack") {
					got = Controller::Test::object_in_pack();
				} else if (what == "click-wait") {
					got = Controller::Test::waiting_for_click();
				} else if (what == "combat") {
					got = gwin->in_combat();
				} else {
					expect(false, "expect-pad " + what, "unknown");
					return;
				}
				expect(got == (want == "yes"), "pad " + what + " " + want, got ? "yes" : "no");
			}
		} else if (cmd == "close") {
			if (win) {
				win->finish();
			} else if (gump) {
				gump->close();
			} else {
				expect(false, "close", "nothing open");
			}
		} else if (cmd == "quit") {
			finish_script();
			quitting_time = QUIT_TIME_YES;
			// A long script can end while a party member or passer-by has started
			// a conversation, whose loop does not look at quitting_time: the
			// results are in, so leave after a few seconds whatever is running.
			std::thread([] {
				std::this_thread::sleep_for(std::chrono::seconds(10));
				std::cout << "MUI-TEST info quit: the game was still running (a conversation?), leaving" << std::endl;
				std::cout.flush();
				std::_Exit(0);
			}).detach();
			if (win) {
				win->finish();
			} else if (gump) {
				gump->close();
			}
		} else {
			more_commands_2 = true;
		}
		if (!more_commands_2) {
		} else if (cmd == "cheats-enabled") {
			// cheats-enabled on|off: the master cheat switch (a test helper; the throwaway config is written, as for any cheat
			// switch).
			cheat.set_enabled(rest == "on");
		} else if (cmd == "npc-join") {
			// npc-join NPC: the NPC joins the party (as the engine's own add_to_party does).
			int num = -1;
			args >> num;
			Actor* npc = gwin->get_npc(num);
			expect(npc && gwin->get_party_man()->add_to_party(npc), cmd + " " + rest, npc ? "refused" : "no such NPC");
		} else if (cmd == "npc-leave") {
			// npc-leave NPC: the NPC leaves the party.
			int num = -1;
			args >> num;
			Actor* npc = gwin->get_npc(num);
			expect(npc && gwin->get_party_man()->remove_from_party(npc), cmd + " " + rest, npc ? "refused" : "no such NPC");
		} else if (cmd == "party-heal") {
			// party-heal: Cheat::heal_party, the Ctrl-Alt-H key.
			cheat.heal_party();
		} else if (cmd == "npc-kill") {
			// npc-kill NPC: the NPC dies where it stands and leaves its body, through the engine's own Actor::die.
			int num = -1;
			args >> num;
			Actor* npc = gwin->get_npc(num);
			if (!npc || num <= 0) {
				expect(false, cmd + " " + rest, "no such NPC");
			} else {
				npc->die(nullptr);
			}
		} else if (cmd == "expect-npc-body") {
			// expect-npc-body NPC yes|no: the NPC's body is known to the game window.
			int         num = -1;
			std::string want;
			args >> num >> want;
			const bool has = gwin->get_body(num) != nullptr;
			expect(has == (want == "yes"), "npc body " + rest, has ? "yes" : "no");
		} else if (cmd == "resurrect-npc") {
			// resurrect-npc NPC in_place|at_avatar|at_home RESULT: Cheat::resurrect_npc, the path of the key, the F2 screen
			// and the cheat window. RESULT is revived, cheats_off, not_an_npc, not_dead or no_body.
			int         num = -1;
			std::string where;
			std::string want;
			args >> num >> where >> want;
			static const char* const names[] = {"revived", "cheats_off", "not_an_npc", "not_dead", "no_body", "not_a_body"};
			const auto               w       = where == "at_home"     ? Cheat::Resurrect_where::at_home
											   : where == "at_avatar" ? Cheat::Resurrect_where::at_avatar
																	  : Cheat::Resurrect_where::in_place;
			const auto               r       = cheat.resurrect_npc(gwin->get_npc(num), w);
			const std::string        got     = names[static_cast<int>(r)];
			expect(got == want, "resurrect " + rest, got);
		} else {
			expect(false, "command " + line, "unknown command");
		}
		if (st.pc >= st.lines.size() && cmd != "open") {
			finish_script();
		}
	}

	void step(Mui_window* win, Modal_gump* gump) {
		State& st = state();
		if (!st.enabled || st.done) {
			return;
		}
		if (gump && st.log_open) {
			st.log_open    = false;
			st.last_opened = win ? class_name(win, typeid(*win)) : class_name(gump, typeid(*gump));
			std::cout << "MUI-TEST info opened " << st.last_opened << std::endl;
		}
		Controller::Test::pump(SDL_GetTicks());
		if (SDL_GetTicks() < st.next_time) {
			return;
		}
		if (st.pc >= st.lines.size()) {
			finish_script();
			return;
		}
		run_command(win, gump);
	}
}    // namespace

bool Mui_selftest::active() {
	return state().enabled;
}

void Mui_selftest::tick(uint32 ticks) {
	static_cast<void>(ticks);
	State& st = state();
	if (!st.enabled) {
		return;
	}
	Gump_manager::modal_frame_hook = &Mui_selftest::on_modal_frame;
	Get_click_frame_hook           = &Mui_selftest::on_conversation_wait;
	Mui_dialogue_test::run_pending();
	// A live window steps the script from its own frame, once.
	if (Mui_window::live_windows().empty()) {
		step(nullptr, nullptr);
	}
	if (st.done && quitting_time == QUIT_TIME_NO) {
		quitting_time = QUIT_TIME_YES;
	}
}

void Mui_selftest::on_window_frame(Mui_window* win) {
	if (!state().enabled) {
		return;
	}
	state().window = win;
	step(win, win);
}

void Mui_selftest::on_modal_frame(Modal_gump* gump) {
	// Themed windows step from their own run().
	if (!state().enabled || dynamic_cast<Mui_window*>(gump) != nullptr) {
		return;
	}
	step(nullptr, gump);
}

void Mui_selftest::on_classic_screen(const char* what) {
	State& st = state();
	if (!st.enabled) {
		return;
	}
	st.log_open    = false;
	st.last_opened = std::string("CheatScreen ") + what;
	std::cout << "MUI-TEST info opened " << st.last_opened << std::endl;
	if (st.escape_classic) {
		st.escape_classic = false;
		push_key(SDLK_ESCAPE, SDL_KMOD_NONE);
	}
}

void Mui_selftest::forget(Mui_window* win) {
	if (state().window == win) {
		state().window = nullptr;
	}
}

void Mui_selftest::on_conversation_wait(Paintable* paint) {
	// Other Get_click users (targeting, number prompts) are left alone, except
	// while a test pad is attached (the map and target mode wait for the pad).
	if (!state().enabled
		|| (dynamic_cast<Conversation*>(paint) == nullptr && dynamic_cast<Text_gump*>(paint) == nullptr
			&& !Controller::Test::attached())) {
		return;
	}
	step(nullptr, nullptr);
}

void Mui_selftest::on_dialogue_frame() {
	if (!state().enabled) {
		return;
	}
	step(nullptr, nullptr);
}

void Mui_selftest::report(bool ok, const std::string& what, const std::string& got) {
	expect(ok, what, got);
}

void Mui_selftest::press_key(int key, int mod) {
	push_key(SDL_Keycode(key), SDL_Keymod(mod));
}

void Mui_selftest::click_window(float wx, float wy, int button) {
	push_click(wx, wy, Uint8(button));
}

bool Mui_selftest::layer_point_to_window(Mui_window* w, int lx, int ly, float& wx, float& wy) {
	return layer_to_window(w, lx, ly, wx, wy);
}

bool Mui_selftest::game_to_window(const Gump* g, int gx, int gy, float& wx, float& wy) {
	if (g) {
		return gump_to_window(g, gx - g->get_x(), gy - g->get_y(), wx, wy);
	}
	int sx;
	int sy;
	Game_window::get_instance()->get_win()->game_to_screen(gx, gy, false, sx, sy);
	SDL_Renderer* r = SDL_GetRenderer(screen_window());
	return r && SDL_RenderCoordinatesToWindow(r, float(sx), float(sy), &wx, &wy);
}

void Mui_selftest::mouse_event(float wx, float wy, int kind, int button) {
	const SDL_WindowID id = SDL_GetWindowID(screen_window());
	SDL_Event          e{};
	if (kind == 0) {
		e.type             = SDL_EVENT_MOUSE_MOTION;
		e.motion.windowID  = id;
		e.motion.x         = wx;
		e.motion.y         = wy;
		e.motion.state     = button ? SDL_BUTTON_MASK(button) : 0;
		e.motion.timestamp = SDL_GetTicksNS();
	} else {
		e.type             = kind == 1 ? SDL_EVENT_MOUSE_BUTTON_DOWN : SDL_EVENT_MOUSE_BUTTON_UP;
		e.button.windowID  = id;
		e.button.button    = Uint8(button);
		e.button.down      = kind == 1;
		e.button.clicks    = 1;
		e.button.x         = wx;
		e.button.y         = wy;
		e.button.timestamp = SDL_GetTicksNS();
	}
	SDL_PushEvent(&e);
}

void Mui_selftest::wheel_window(float wx, float wy, int dy) {
	// A non-modal gump takes the wheel by the pointer position, not the event's: move the pointer there first,
	// else the wheel falls through to the cheat world scroll (16 full repaints per step).
	SDL_Event m{};
	m.type             = SDL_EVENT_MOUSE_MOTION;
	m.motion.windowID  = SDL_GetWindowID(screen_window());
	m.motion.x         = wx;
	m.motion.y         = wy;
	m.motion.timestamp = SDL_GetTicksNS();
	SDL_PushEvent(&m);
	SDL_Event e{};
	e.type            = SDL_EVENT_MOUSE_WHEEL;
	e.wheel.windowID  = SDL_GetWindowID(screen_window());
	e.wheel.x         = 0;
	e.wheel.y         = float(dy);
	e.wheel.direction = SDL_MOUSEWHEEL_NORMAL;
	e.wheel.mouse_x   = wx;
	e.wheel.mouse_y   = wy;
	e.wheel.timestamp = SDL_GetTicksNS();
#if SDL_VERSION_ATLEAST(3, 2, 12)
	e.wheel.integer_y = dy;
#endif
	SDL_PushEvent(&e);
}

void Mui_selftest::swipe_window(float wx, float wy, float dx, float dy) {
	SDL_Event m{};
	m.type             = SDL_EVENT_MOUSE_MOTION;
	m.motion.windowID  = SDL_GetWindowID(screen_window());
	m.motion.x         = wx;
	m.motion.y         = wy;
	m.motion.timestamp = SDL_GetTicksNS();
	SDL_PushEvent(&m);
	const int slices = std::max(1, int(std::ceil(std::max(std::fabs(dx), std::fabs(dy)) / 0.37f)));
	for (int i = 0; i < slices; ++i) {
		SDL_Event e{};
		e.type            = SDL_EVENT_MOUSE_WHEEL;
		e.wheel.windowID  = SDL_GetWindowID(screen_window());
		e.wheel.x         = dx / float(slices);
		e.wheel.y         = dy / float(slices);
		e.wheel.direction = SDL_MOUSEWHEEL_NORMAL;
		e.wheel.mouse_x   = wx;
		e.wheel.mouse_y   = wy;
		e.wheel.timestamp = SDL_GetTicksNS();
		SDL_PushEvent(&e);
	}
}

bool Mui_selftest::pinch_window(float wx, float wy, float scale) {
#if SDL_VERSION_ATLEAST(3, 4, 0)
	SDL_Event m{};
	m.type             = SDL_EVENT_MOUSE_MOTION;
	m.motion.windowID  = SDL_GetWindowID(screen_window());
	m.motion.x         = wx;
	m.motion.y         = wy;
	m.motion.timestamp = SDL_GetTicksNS();
	SDL_PushEvent(&m);
	for (const SDL_EventType t : {SDL_EVENT_PINCH_BEGIN, SDL_EVENT_PINCH_UPDATE, SDL_EVENT_PINCH_END}) {
		SDL_Event e{};
		e.type            = t;
		e.pinch.windowID  = SDL_GetWindowID(screen_window());
		e.pinch.scale     = t == SDL_EVENT_PINCH_UPDATE ? scale : 1.0f;
		e.pinch.timestamp = SDL_GetTicksNS();
		SDL_PushEvent(&e);
	}
	return true;
#else
	ignore_unused_variable_warning(wx, wy, scale);
	return false;
#endif
}

void Mui_selftest::set_wait(uint32 ms) {
	state().next_time = SDL_GetTicks() + ms;
}

void Mui_selftest::repeat_command(uint32 ms) {
	State& st = state();
	--st.pc;
	st.next_time = SDL_GetTicks() + ms;
}
