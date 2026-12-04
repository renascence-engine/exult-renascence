/*
 *  Copyright (C) 2026  The Exult Team
 *
 *  This program is free software; you can redistribute it and/or modify
 *  it under the terms of the GNU General Public License as published by
 *  the Free Software Foundation; either version 2 of the License, or
 *  (at your option) any later version.
 *
 *  This program is distributed in the hope that it will be useful,
 *  but WITHOUT ANY WARRANTY; without even the implied warranty of
 *  MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
 *  GNU General Public License for more details.
 *
 *  You should have received a copy of the GNU General Public License
 *  along with this program; if not, write to the Free Software
 *  Foundation, Inc., 59 Temple Place - Suite 330, Boston, MA 02111-1307, USA.
 */
#ifdef HAVE_CONFIG_H
#	include <config.h>
#endif
#include "Controller.h"

#include "Configuration.h"
#include "Pad_logic.h"
#include "actors.h"
#include "databuf.h"
#include "effects.h"
#include "exult.h"
#include "exult_flx.h"
#include "find_nearby.h"
#include "fnames.h"
#include "gamemap.h"
#include "gamewin.h"
#include "imagewin.h"
#include "items.h"
#include "keyactions.h"
#include "keys.h"
#include "monsters.h"
#include "mouse.h"
#include "party.h"
#include "paths.h"
#include "schedule.h"
#include "shapeinf.h"
#include "utils.h"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <cstdlib>
#include <fstream>
#include <iostream>
#include <sstream>
#include <vector>

namespace Controller {
	namespace {
		// exultmsg.txt ids of the controller block 0xFC0-0xFFF.
		constexpr int msg_auto_on      = 0xFC8;
		constexpr int msg_auto_off     = 0xFC9;
		constexpr int msg_no_target    = 0xFCA;
		constexpr int msg_ready        = 0xFCB;
		constexpr int msg_gone         = 0xFCC;
		constexpr int msg_target       = 0xFCD;
		constexpr int msg_radial_first = 0xFD0;    // Inventory, Spellbook, Journal, Combat.
		constexpr int msg_glyph_first  = 0xFE0;    // Xbox names, in Pad_button order.
		constexpr int radial_count     = 4;
		// SDL_TOUCH_MOUSEID (a macro with an old-style cast).
		constexpr SDL_MouseID touch_mouse_id = static_cast<SDL_MouseID>(-1);
		enum class Style : unsigned char {
			xbox,
			playstation,
			nintendo,
			deck
		};

		struct State {
			bool           loaded     = false;
			bool           on         = true;
			float          dead_zone  = 0.25F;
			float          speed_pct  = 100.0F;
			std::string    glyph_pref = "auto";
			Controller_map map;
			SDL_JoystickID active    = 0;
			bool           last_pad  = false;
			bool           lt_down   = false;
			bool           rt_down   = false;
			bool           click_on  = false;    // PAD_CLICK held.
			Pad_button::Id click_btn = Pad_button::A;
			Pad_button::Id pressing  = Pad_button::A;    // Button whose key action is running.
			bool           snap_on   = false;            // PAD_CURSOR_SNAP held.
			bool           snap_arm  = true;             // The stick came back to the middle.
			bool           radial_on = false;
			int            radial_at = -1;
			bool           down[Pad_button::Count]{};
			SDL_Keymod     down_mod[Pad_button::Count]{};
			uint32         last_tick   = 0;
			float          carry_x     = 0;
			float          carry_y     = 0;
			int            party_at    = 0;
			bool           auto_target = false;
			uint32         last_auto   = 0;
			long           target      = -1;
			long           target_x    = -1;    // Where the cursor went for it.
			long           target_y    = -1;
			bool           moving      = false;    // Cursor was moved by the stick last pass.
			SDL_JoystickID test_pad    = 0;
			SDL_Joystick*  test_joy    = nullptr;
		};

		State& st() {
			static State s;
			return s;
		}

		// Temporary monsters have no NPC number (it is -1), so an actor is known by its address while it exists.
		long actor_id(const Actor* a) {
			return static_cast<long>(reinterpret_cast<std::uintptr_t>(a));
		}

		std::string trim_copy(const std::string& s) {
			const auto b = s.find_first_not_of(" \t\r\n");
			if (b == std::string::npos) {
				return {};
			}
			return s.substr(b, s.find_last_not_of(" \t\r\n") - b + 1);
		}

		std::string lower(std::string s) {
			for (auto& c : s) {
				c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
			}
			return s;
		}

		std::string msg(int id) {
			return get_text_msg(id - msg_file_start);
		}

		// Reads the configuration and the map once.
		void ensure_loaded() {
			State& s = st();
			if (s.loaded) {
				return;
			}
			s.loaded = true;
			if (!config) {
				return;
			}
			std::string v;
			config->value("config/input/controller/enabled", v, "yes");
			s.on   = lower(trim_copy(v)) != "no";
			int dz = 25;
			config->value("config/input/controller/deadzone", dz, 25);
			s.dead_zone = static_cast<float>(std::clamp(dz, 5, 90)) / 100.0F;
			int sp      = 100;
			config->value("config/input/controller/cursor_speed", sp, 100);
			s.speed_pct = static_cast<float>(std::clamp(sp, 10, 400));
			config->value("config/input/controller/glyphs", s.glyph_pref, "auto");
			s.glyph_pref = lower(trim_copy(s.glyph_pref));
			// The map: the file named in the configuration, the mod's, or the bundled one.
			std::string text;
			std::string path;
			config->value("config/input/controller/map", path, "");
			path     = trim_copy(path);
			bool got = false;
			if (!path.empty()) {
				std::ifstream in(path);
				if (in) {
					std::ostringstream ss;
					ss << in.rdbuf();
					text = ss.str();
					got  = true;
				} else {
					std::cerr << "Controller: cannot read the map " << path << std::endl;
				}
			}
			if (!got && U7exists(PATCH_CONTROLLER_MAP)) {
				if (auto in = U7open_in(PATCH_CONTROLLER_MAP, true)) {
					std::ostringstream ss;
					ss << in->rdbuf();
					text = ss.str();
					got  = true;
				}
			}
			if (!got) {
				try {
					IExultDataSource ds(File_spec(BUNDLE_CHECK(BUNDLE_EXULT_FLX, EXULT_FLX)), EXULT_FLX_CONTROLLER_MAP_TXT);
					if (ds.good() && ds.getSize() > 0) {
						text.assign(reinterpret_cast<const char*>(ds.getPtr()), ds.getSize());
					}
				} catch (const std::exception& e) {
					std::cerr << "Controller: cannot read the bundled map: " << e.what() << std::endl;
				}
			}
			std::vector<std::string> errors;
			s.map = Controller_map::load(text, errors);
			for (const auto& e : errors) {
				std::cerr << "Controller map: " << e << std::endl;
			}
		}

		bool pad_button_from_sdl(SDL_GamepadButton b, Pad_button::Id& out) {
			switch (b) {
			case SDL_GAMEPAD_BUTTON_SOUTH:
				out = Pad_button::A;
				return true;
			case SDL_GAMEPAD_BUTTON_EAST:
				out = Pad_button::B;
				return true;
			case SDL_GAMEPAD_BUTTON_WEST:
				out = Pad_button::X;
				return true;
			case SDL_GAMEPAD_BUTTON_NORTH:
				out = Pad_button::Y;
				return true;
			case SDL_GAMEPAD_BUTTON_BACK:
				out = Pad_button::View;
				return true;
			case SDL_GAMEPAD_BUTTON_START:
				out = Pad_button::Menu;
				return true;
			case SDL_GAMEPAD_BUTTON_LEFT_STICK:
				out = Pad_button::L3;
				return true;
			case SDL_GAMEPAD_BUTTON_RIGHT_STICK:
				out = Pad_button::R3;
				return true;
			case SDL_GAMEPAD_BUTTON_LEFT_SHOULDER:
				out = Pad_button::LB;
				return true;
			case SDL_GAMEPAD_BUTTON_RIGHT_SHOULDER:
				out = Pad_button::RB;
				return true;
			case SDL_GAMEPAD_BUTTON_DPAD_UP:
				out = Pad_button::Up;
				return true;
			case SDL_GAMEPAD_BUTTON_DPAD_DOWN:
				out = Pad_button::Down;
				return true;
			case SDL_GAMEPAD_BUTTON_DPAD_LEFT:
				out = Pad_button::Left;
				return true;
			case SDL_GAMEPAD_BUTTON_DPAD_RIGHT:
				out = Pad_button::Right;
				return true;
			case SDL_GAMEPAD_BUTTON_MISC1:
				out = Pad_button::Share;
				return true;
			default:
				return false;
			}
		}

		Style style_in_use() {
			const State& s = st();
			if (s.glyph_pref == "xbox") {
				return Style::xbox;
			}
			if (s.glyph_pref == "playstation") {
				return Style::playstation;
			}
			if (s.glyph_pref == "nintendo") {
				return Style::nintendo;
			}
			if (s.glyph_pref == "deck") {
				return Style::deck;
			}
			SDL_Gamepad* pad = s.active ? SDL_GetGamepadFromID(s.active) : nullptr;
			if (!pad) {
				return Style::xbox;
			}
			switch (SDL_GetGamepadType(pad)) {
			case SDL_GAMEPAD_TYPE_PS3:
			case SDL_GAMEPAD_TYPE_PS4:
			case SDL_GAMEPAD_TYPE_PS5:
				return Style::playstation;
			case SDL_GAMEPAD_TYPE_NINTENDO_SWITCH_PRO:
			case SDL_GAMEPAD_TYPE_NINTENDO_SWITCH_JOYCON_LEFT:
			case SDL_GAMEPAD_TYPE_NINTENDO_SWITCH_JOYCON_RIGHT:
			case SDL_GAMEPAD_TYPE_NINTENDO_SWITCH_JOYCON_PAIR:
				return Style::nintendo;
			default:
				return Style::xbox;
			}
		}

		// Window coordinates of the cursor, for the mouse events made here.
		void cursor_window_pos(float& wx, float& wy) {
			Game_window* gwin = Game_window::get_instance();
			int          sx   = 0;
			int          sy   = 0;
			gwin->get_win()->game_to_screen(
					Mouse::mouse()->get_mousex(), Mouse::mouse()->get_mousey(), gwin->get_fastmouse(), sx, sy);
			wx              = static_cast<float>(sx);
			wy              = static_cast<float>(sy);
			SDL_Renderer* r = SDL_GetRenderer(gwin->get_win()->get_screen_window());
			if (r) {
				SDL_RenderCoordinatesToWindow(r, wx, wy, &wx, &wy);
			}
		}

		void push_mouse_button(bool down) {
			float wx = 0;
			float wy = 0;
			cursor_window_pos(wx, wy);
			SDL_Event e;
			SDL_zero(e);
			e.type             = down ? SDL_EVENT_MOUSE_BUTTON_DOWN : SDL_EVENT_MOUSE_BUTTON_UP;
			e.button.which     = pad_mouse_id;
			e.button.button    = SDL_BUTTON_LEFT;
			e.button.down      = down;
			e.button.clicks    = 1;
			e.button.x         = wx;
			e.button.y         = wy;
			e.button.timestamp = SDL_GetTicksNS();
			SDL_PushEvent(&e);
		}

		void push_mouse_motion() {
			float wx = 0;
			float wy = 0;
			cursor_window_pos(wx, wy);
			SDL_Event e;
			SDL_zero(e);
			e.type             = SDL_EVENT_MOUSE_MOTION;
			e.motion.which     = pad_mouse_id;
			e.motion.state     = st().click_on ? SDL_BUTTON_LMASK : 0;
			e.motion.x         = wx;
			e.motion.y         = wy;
			e.motion.timestamp = SDL_GetTicksNS();
			SDL_PushEvent(&e);
		}

		// Puts the cursor at a game position now, and tells the main loop.
		void put_cursor(int gx, int gy) {
			Game_window* gwin = Game_window::get_instance();
			gx                = std::clamp(gx, 0, std::max(gwin->get_width() - 1, 0));
			gy                = std::clamp(gy, 0, std::max(gwin->get_height() - 1, 0));
			Mouse::mouse()->move(gx, gy);
			Mouse::mouse_update = true;
			push_mouse_motion();
		}

		bool on_screen(const TileRect& r) {
			Game_window* gwin = Game_window::get_instance();
			return r.x + r.w > 0 && r.y + r.h > 0 && r.x < gwin->get_width() && r.y < gwin->get_height();
		}

		void centre_of(const Game_object* obj, int& x, int& y) {
			const TileRect r = Game_window::get_instance()->get_shape_rect(obj);
			x                = r.x + (r.w / 2);
			y                = r.y + (r.h / 2);
		}

		// Hostile, living, visible non-party actors near the avatar: ones
		// of evil or chaotic alignment, in a fight, or after the party.
		std::vector<Actor*> hostile_actors() {
			std::vector<Actor*> out;
			Game_window*        gwin = Game_window::get_instance();
			Actor*              av   = gwin->get_main_actor();
			if (!av) {
				return out;
			}
			Actor_vector vec;
			av->find_nearby_actors(vec, c_any_shapenum, 16, 0);
			for (Actor* a : vec) {
				if (!a || a == av || a->is_in_party() || a->is_dead() || a->get_flag(Obj_flags::invisible)) {
					continue;
				}
				if (a->get_info().is_body_shape()) {
					continue;
				}
				Game_object* tgt     = a->get_target();
				Actor*       ta      = tgt ? tgt->as_actor() : nullptr;
				const bool   hostile = a->get_effective_alignment() >= Actor::evil || a->get_schedule_type() == Schedule::combat
									 || (ta && ta->is_in_party());
				if (!hostile || !on_screen(gwin->get_shape_rect(a))) {
					continue;
				}
				out.push_back(a);
			}
			return out;
		}

		// Hostile actors, nearest first.
		std::vector<Actor*> ordered_targets() {
			std::vector<Actor*>            list = hostile_actors();
			Actor*                         av   = Game_window::get_instance()->get_main_actor();
			std::vector<Pad_logic::Target> t;
			for (Actor* a : list) {
				const Tile_coord d1 = a->get_tile();
				const Tile_coord d0 = av->get_tile();
				const long       dx = d1.tx - d0.tx;
				const long       dy = d1.ty - d0.ty;
				t.push_back({actor_id(a), (dx * dx) + (dy * dy)});
			}
			std::vector<Actor*> out;
			for (const long id : Pad_logic::order_targets(t)) {
				for (Actor* a : list) {
					if (actor_id(a) == id) {
						out.push_back(a);
						break;
					}
				}
			}
			return out;
		}

		// Moves the cursor to an actor and, in combat, attacks it the way a
		// double-click on it does.
		void aim_at(Actor* a, bool commit) {
			State&       s    = st();
			Game_window* gwin = Game_window::get_instance();
			int          x    = 0;
			int          y    = 0;
			centre_of(a, x, y);
			s.target   = actor_id(a);
			s.target_x = x;
			s.target_y = y;
			put_cursor(x, y);
			if (commit && gwin->in_combat()) {
				gwin->double_clicked(x, y);
			}
		}

		// Objects the stick can snap the cursor to.
		void snap_points(std::vector<Pad_logic::Point>& pts) {
			Game_window* gwin = Game_window::get_instance();
			Actor*       av   = gwin->get_main_actor();
			if (!av) {
				return;
			}
			Game_object_vector vec;
			Game_object::find_nearby(vec, av->get_tile(), c_any_shapenum, 14, static_cast<int>(FindMask::Normal));
			for (Game_object* o : vec) {
				const Shape_info& info = o->get_info();
				const auto        cls  = info.get_shape_class();
				const bool        use  = o->as_actor() != nullptr
								 || (cls == Shape_info::container || cls == Shape_info::quantity || cls == Shape_info::quality_flags
									 || cls == Shape_info::spellbook || cls == Shape_info::virtue_stone
									 || cls == Shape_info::monster || cls == Shape_info::human || info.is_door());
				if (!use || o->get_flag(Obj_flags::invisible) || !on_screen(gwin->get_shape_rect(o))) {
					continue;
				}
				int x = 0;
				int y = 0;
				centre_of(o, x, y);
				pts.push_back({x, y});
			}
		}

		void open_radial_choice(int at) {
			State& s = st();
			if (at == s.radial_at) {
				return;
			}
			s.radial_at = at;
			if (at >= 0) {
				Game_window::get_instance()->get_effects()->center_text(msg(msg_radial_first + at).c_str());
			}
		}

		void run_radial(int at) {
			int p[c_maxparams] = {-1, -1, -1, -1};
			switch (at) {
			case 0:
				ActionInventory(p);
				break;
			case 1:
				p[0] = 761;
				ActionUseItem(p);
				break;
			case 2:
				ActionNotebook(p);
				break;
			case 3:
				ActionCombat(p);
				break;
			default:
				break;
			}
		}

		void release_held() {
			State& s = st();
			if (s.click_on) {
				s.click_on = false;
				push_mouse_button(false);
			}
			s.snap_on   = false;
			s.radial_on = false;
			s.radial_at = -1;
			s.lt_down   = false;
			s.rt_down   = false;
			std::fill(std::begin(s.down), std::end(s.down), false);
		}

		void send_button(Pad_button::Id id, bool down, bool dragging) {
			State& s = st();
			if (!keybinder) {
				return;
			}
			SDL_Event ev;
			SDL_zero(ev);
			ev.type    = down ? SDL_EVENT_KEY_DOWN : SDL_EVENT_KEY_UP;
			ev.key.key = pad_key_base + static_cast<SDL_Keycode>(id);
			if (down) {
				// A pad button pressed while an item is dragged does
				// nothing, but the one that holds the click.
				if (dragging && (!s.click_on || s.click_btn != id)) {
					return;
				}
				s.down_mod[id] = s.lt_down ? SDL_KMOD_LSHIFT : SDL_KMOD_NONE;
			}
			ev.key.mod  = s.down_mod[id];
			ev.key.down = down;
			s.down[id]  = down;
			if (down) {
				s.pressing = id;
			}
			keybinder->HandleEvent(ev);
		}

		void say_ready() {
			State&       s    = st();
			Game_window* gwin = Game_window::get_instance();
			if (!gwin || !gwin->get_effects() || !s.on) {
				return;
			}
			std::string          t      = msg(msg_ready);
			const Pad_button::Id ids[3] = {Pad_button::A, Pad_button::X, Pad_button::B};
			for (int i = 0; i < 3; i++) {
				const std::string key = "%" + std::to_string(i + 1);
				const auto        at  = t.find(key);
				if (at != std::string::npos) {
					t.replace(at, key.size(), glyph(ids[i]));
				}
			}
			gwin->get_effects()->center_text(t.c_str());
		}
	}    // namespace

	bool enabled() {
		ensure_loaded();
		return st().on;
	}

	std::string default_keys_text() {
		ensure_loaded();
		if (!st().on) {
			return {};
		}
		return st().map.to_keys_text(Pad_context::world);
	}

	void reload() {
		release_held();
		st().loaded = false;
		ensure_loaded();
		if (keybinder) {
			keybinder->LoadConfigured();
		}
	}

	bool last_input_was_pad() {
		return st().last_pad;
	}

	long last_target() {
		return st().target;
	}

	std::string glyph(Pad_button::Id b) {
		ensure_loaded();
		static const char* const ps[Pad_button::Count]
				= {"Cross", "Circle", "Square", "Triangle", "Create", "Options", "L3",   "R3",
				   "L1",    "R1",     "Up",     "Down",     "Left",   "Right",   "Mute", "R2"};
		static const char* const nin[Pad_button::Count]
				= {"B", "A", "Y", "X", "-", "+", "L3", "R3", "L", "R", "Up", "Down", "Left", "Right", "Capture", "ZR"};
		static const char* const deck[Pad_button::Count]
				= {"A", "B", "X", "Y", "View", "Menu", "L3", "R3", "L1", "R1", "Up", "Down", "Left", "Right", "...", "R2"};
		if (b < 0 || b >= Pad_button::Count) {
			return {};
		}
		switch (style_in_use()) {
		case Style::playstation:
			return ps[b];
		case Style::nintendo:
			return nin[b];
		case Style::deck:
			return deck[b];
		default:
			return msg(msg_glyph_first + b);
		}
	}

	void observe(const SDL_Event& ev, bool dragging) {
		State& s = st();
		switch (ev.type) {
		case SDL_EVENT_KEY_DOWN:
		case SDL_EVENT_MOUSE_BUTTON_DOWN:
			if (ev.type == SDL_EVENT_KEY_DOWN && ev.key.key >= pad_key_base && ev.key.key < pad_key_base + Pad_button::Count) {
				break;
			}
			if (ev.type == SDL_EVENT_MOUSE_BUTTON_DOWN && ev.button.which == pad_mouse_id) {
				break;
			}
			s.last_pad = false;
			break;
		case SDL_EVENT_MOUSE_MOTION:
			// A real mouse takes the hints back; the cursor events made
			// here carry pad_mouse_id.
			if (ev.motion.which != pad_mouse_id && ev.motion.which != touch_mouse_id) {
				s.last_pad = false;
			}
			break;
		case SDL_EVENT_GAMEPAD_ADDED:
			if (Game_window::get_instance() && Game_window::get_instance()->get_main_actor()) {
				ensure_loaded();
				say_ready();
			}
			break;
		case SDL_EVENT_GAMEPAD_REMOVED:
			if (s.active == ev.gdevice.which) {
				release_held();
				s.active = 0;
				if (s.on && Game_window::get_instance() && Game_window::get_instance()->get_effects()) {
					Game_window::get_instance()->get_effects()->center_text(msg(msg_gone).c_str());
				}
			}
			break;
		case SDL_EVENT_GAMEPAD_BUTTON_DOWN:
		case SDL_EVENT_GAMEPAD_BUTTON_UP: {
			ensure_loaded();
			if (!s.on) {
				break;
			}
			Pad_button::Id id;
			if (!pad_button_from_sdl(static_cast<SDL_GamepadButton>(ev.gbutton.button), id)) {
				break;
			}
			s.active   = ev.gbutton.which;
			s.last_pad = true;
			send_button(id, ev.gbutton.down, dragging);
			break;
		}
		case SDL_EVENT_GAMEPAD_AXIS_MOTION: {
			ensure_loaded();
			if (!s.on) {
				break;
			}
			const auto  axis = static_cast<SDL_GamepadAxis>(ev.gaxis.axis);
			const float v    = Pad_logic::axis_to_float(ev.gaxis.value);
			if (axis == SDL_GAMEPAD_AXIS_LEFT_TRIGGER) {
				s.lt_down = Pad_logic::trigger_state(s.lt_down, v);
				if (s.lt_down) {
					s.last_pad = true;
				}
				s.active = ev.gaxis.which;
			} else if (axis == SDL_GAMEPAD_AXIS_RIGHT_TRIGGER) {
				const bool now = Pad_logic::trigger_state(s.rt_down, v);
				if (now != s.rt_down) {
					s.rt_down  = now;
					s.active   = ev.gaxis.which;
					s.last_pad = true;
					send_button(Pad_button::RT, now, dragging);
				}
			} else if (axis == SDL_GAMEPAD_AXIS_RIGHTX || axis == SDL_GAMEPAD_AXIS_RIGHTY) {
				s.active = ev.gaxis.which;
				if (std::abs(ev.gaxis.value) > 16000) {
					s.last_pad = true;
				}
			}
			break;
		}
		default:
			break;
		}
	}

	int click_event(const SDL_Event& ev, int& x, int& y) {
		State& s = st();
		ensure_loaded();
		if (!s.on) {
			return 0;
		}
		if (ev.type == SDL_EVENT_GAMEPAD_AXIS_MOTION) {
			observe(ev, false);    // Triggers and sticks only; no key actions here.
			return 0;
		}
		s.active   = ev.gbutton.which;
		s.last_pad = true;
		switch (ev.gbutton.button) {
		case SDL_GAMEPAD_BUTTON_SOUTH:
		case SDL_GAMEPAD_BUTTON_WEST:
			x = Mouse::mouse()->get_mousex();
			y = Mouse::mouse()->get_mousey();
			return 1;
		case SDL_GAMEPAD_BUTTON_EAST:
			return 2;
		default:
			return 0;
		}
	}

	void tick(uint32 ticks) {
		State& s = st();
		if (!s.loaded || !s.on || !s.active) {
			s.last_tick = ticks;
			return;
		}
		SDL_Gamepad* pad  = SDL_GetGamepadFromID(s.active);
		Game_window* gwin = Game_window::get_instance();
		if (!pad || !gwin || !gwin->get_main_actor()) {
			s.last_tick = ticks;
			return;
		}
		const uint32 dt            = ticks - s.last_tick;
		s.last_tick                = ticks;
		const Pad_logic::Stick st_ = Pad_logic::shape_stick(
				Pad_logic::axis_to_float(SDL_GetGamepadAxis(pad, SDL_GAMEPAD_AXIS_RIGHTX)),
				Pad_logic::axis_to_float(SDL_GetGamepadAxis(pad, SDL_GAMEPAD_AXIS_RIGHTY)), s.dead_zone);
		const bool pushed = st_.x != 0 || st_.y != 0;
		if (s.radial_on) {
			open_radial_choice(Pad_logic::pick_radial(st_, radial_count));
		} else if (pushed && s.snap_on) {
			// A flick picks the next object in that direction; the stick has
			// to come back to the middle before the next one.
			const float len = std::sqrt((st_.x * st_.x) + (st_.y * st_.y));
			if (s.snap_arm && len > 0.6F) {
				s.snap_arm = false;
				std::vector<Pad_logic::Point> pts;
				snap_points(pts);
				const int at
						= Pad_logic::pick_snap({Mouse::mouse()->get_mousex(), Mouse::mouse()->get_mousey()}, st_.x, st_.y, pts);
				if (at >= 0) {
					put_cursor(pts[at].x, pts[at].y);
				}
			}
		} else if (pushed) {
			const float base = static_cast<float>(std::max(gwin->get_width(), gwin->get_height())) * 0.9F * (s.speed_pct / 100.0F);
			const auto  step = Pad_logic::cursor_step(st_, base, dt);
			Pad_logic::Cursor c{
					static_cast<float>(Mouse::mouse()->get_mousex()) + s.carry_x,
					static_cast<float>(Mouse::mouse()->get_mousey()) + s.carry_y};
			c            = Pad_logic::move_cursor(c, step, gwin->get_width(), gwin->get_height());
			const int nx = static_cast<int>(c.x);
			const int ny = static_cast<int>(c.y);
			s.carry_x    = c.x - static_cast<float>(nx);
			s.carry_y    = c.y - static_cast<float>(ny);
			if (nx != Mouse::mouse()->get_mousex() || ny != Mouse::mouse()->get_mousey()) {
				put_cursor(nx, ny);
			}
		}
		if (!pushed) {
			s.snap_arm = true;
			s.carry_x  = 0;
			s.carry_y  = 0;
		}
		// Auto-target: while in combat with no live target, aim at the
		// nearest hostile one, a few times a second.
		if (s.auto_target && gwin->in_combat() && ticks - s.last_auto > 700) {
			s.last_auto      = ticks;
			Game_object* cur = gwin->get_main_actor()->get_target();
			Actor*       ca  = cur ? cur->as_actor() : nullptr;
			if (!ca || ca->is_dead()) {
				const auto list = ordered_targets();
				if (!list.empty()) {
					aim_at(list.front(), true);
				}
			}
		}
	}

	// ---- Key actions ----
	void ActionPadClick(const int* /*params*/) {
		State& s = st();
		if (!s.click_on) {
			s.click_on  = true;
			s.click_btn = s.pressing;
			push_mouse_button(true);
		}
	}

	void ActionPadClickRelease(const int* /*params*/) {
		State& s = st();
		if (s.click_on) {
			s.click_on = false;
			push_mouse_button(false);
		}
	}

	void ActionPadDoubleClick(const int* /*params*/) {
		Game_window* gwin = Game_window::get_instance();
		gwin->double_clicked(Mouse::mouse()->get_mousex(), Mouse::mouse()->get_mousey());
		Mouse::mouse()->set_speed_cursor();
	}

	void ActionPadSnap(const int* /*params*/) {
		st().snap_on  = true;
		st().snap_arm = true;
	}

	void ActionPadSnapRelease(const int* /*params*/) {
		st().snap_on = false;
	}

	void ActionPadRadial(const int* /*params*/) {
		st().radial_on = true;
		st().radial_at = -1;
	}

	void ActionPadRadialRelease(const int* /*params*/) {
		State& s = st();
		if (!s.radial_on) {
			return;
		}
		s.radial_on  = false;
		const int at = s.radial_at;
		s.radial_at  = -1;
		if (at >= 0) {
			run_radial(at);
		}
	}

	static void party_step(int dir) {
		Game_window* gwin  = Game_window::get_instance();
		const int    count = gwin->get_party_man()->get_count() + 1;    // With the avatar.
		State&       s     = st();
		s.party_at         = ((s.party_at + dir) % count + count) % count;
		int p[c_maxparams] = {s.party_at, -1, -1, -1};
		ActionInventory(p);
	}

	void ActionPadPartyNext(const int* /*params*/) {
		party_step(1);
	}

	void ActionPadPartyPrev(const int* /*params*/) {
		party_step(-1);
	}

	void ActionPadTargetNext(const int* /*params*/) {
		State&            s    = st();
		const auto        list = ordered_targets();
		std::vector<long> ids;
		ids.reserve(list.size());
		for (Actor* a : list) {
			ids.push_back(actor_id(a));
		}
		const long next = Pad_logic::next_target(ids, s.target);
		if (next < 0) {
			Game_window::get_instance()->get_effects()->center_text(msg(msg_no_target).c_str());
			return;
		}
		for (Actor* a : list) {
			if (actor_id(a) == next) {
				aim_at(a, true);
				std::string label = msg(msg_target);
				const auto  at    = label.find("%1");
				if (at != std::string::npos) {
					label.replace(at, 2, a->get_npc_name());
				}
				Game_window::get_instance()->get_effects()->center_text(label.c_str());
				break;
			}
		}
	}

	void ActionPadAutoTarget(const int* /*params*/) {
		State& s      = st();
		s.auto_target = !s.auto_target;
		s.last_auto   = 0;
		Game_window::get_instance()->get_effects()->center_text(msg(s.auto_target ? msg_auto_on : msg_auto_off).c_str());
	}

	namespace Test {
		namespace {
			bool name_to_sdl_button(const std::string& name, SDL_GamepadButton& out) {
				Pad_button::Id id;
				if (!Pad_button::from_name(name, id)) {
					return false;
				}
				static const SDL_GamepadButton table[Pad_button::Count]
						= {SDL_GAMEPAD_BUTTON_SOUTH,          SDL_GAMEPAD_BUTTON_EAST,        SDL_GAMEPAD_BUTTON_WEST,
						   SDL_GAMEPAD_BUTTON_NORTH,          SDL_GAMEPAD_BUTTON_BACK,        SDL_GAMEPAD_BUTTON_START,
						   SDL_GAMEPAD_BUTTON_LEFT_STICK,     SDL_GAMEPAD_BUTTON_RIGHT_STICK, SDL_GAMEPAD_BUTTON_LEFT_SHOULDER,
						   SDL_GAMEPAD_BUTTON_RIGHT_SHOULDER, SDL_GAMEPAD_BUTTON_DPAD_UP,     SDL_GAMEPAD_BUTTON_DPAD_DOWN,
						   SDL_GAMEPAD_BUTTON_DPAD_LEFT,      SDL_GAMEPAD_BUTTON_DPAD_RIGHT,  SDL_GAMEPAD_BUTTON_MISC1,
						   SDL_GAMEPAD_BUTTON_COUNT};    // RT is an axis.
				out = table[id];
				return id != Pad_button::RT;
			}
		}    // namespace

		bool attach() {
			State& s = st();
			if (s.test_pad) {
				return true;
			}
			SDL_SetHint(SDL_HINT_JOYSTICK_ALLOW_BACKGROUND_EVENTS, "1");
			SDL_VirtualJoystickDesc desc;
			SDL_INIT_INTERFACE(&desc);
			desc.type       = SDL_JOYSTICK_TYPE_GAMEPAD;
			desc.naxes      = SDL_GAMEPAD_AXIS_COUNT;
			desc.nbuttons   = SDL_GAMEPAD_BUTTON_COUNT;
			desc.vendor_id  = 0x045E;    // Microsoft
			desc.product_id = 0x02FD;    // Xbox One S pad
			desc.name       = "Exult virtual Xbox pad";
			s.test_pad      = SDL_AttachVirtualJoystick(&desc);
			if (!s.test_pad) {
				std::cout << "MUI-TEST info pad: cannot attach: " << SDL_GetError() << std::endl;
				return false;
			}
			s.test_joy = SDL_OpenJoystick(s.test_pad);
			return s.test_joy != nullptr;
		}

		bool attached() {
			return st().test_pad != 0;
		}

		double bench_tick(int passes) {
			// Mean cost of one Controller::tick with the pad as it is now
			// (idle: sticks centred), in microseconds, for the rule 9 report.
			if (passes < 1) {
				return -1;
			}
			const auto t0 = std::chrono::steady_clock::now();
			uint32     t  = SDL_GetTicks();
			for (int i = 0; i < passes; ++i) {
				tick(t += 16);
			}
			const auto t1 = std::chrono::steady_clock::now();
			return std::chrono::duration<double, std::micro>(t1 - t0).count() / passes;
		}

		bool detach() {
			State& s = st();
			if (!s.test_pad) {
				return false;
			}
			if (s.test_joy) {
				SDL_CloseJoystick(s.test_joy);
				s.test_joy = nullptr;
			}
			SDL_DetachVirtualJoystick(s.test_pad);
			s.test_pad = 0;
			return true;
		}

		bool button(const std::string& name, bool down) {
			State& s = st();
			if (!s.test_joy) {
				return false;
			}
			std::string up = name;
			for (auto& c : up) {
				c = static_cast<char>(std::toupper(static_cast<unsigned char>(c)));
			}
			if (up == "RT" || up == "LT") {
				return axis(up, down ? 32767 : 0);
			}
			SDL_GamepadButton b;
			if (!name_to_sdl_button(up, b)) {
				return false;
			}
			return SDL_SetJoystickVirtualButton(s.test_joy, static_cast<int>(b), down);
		}

		bool axis(const std::string& name, int value) {
			State& s = st();
			if (!s.test_joy) {
				return false;
			}
			std::string up = name;
			for (auto& c : up) {
				c = static_cast<char>(std::toupper(static_cast<unsigned char>(c)));
			}
			int  idx     = -1;
			bool trigger = false;
			if (up == "LEFTX") {
				idx = SDL_GAMEPAD_AXIS_LEFTX;
			} else if (up == "LEFTY") {
				idx = SDL_GAMEPAD_AXIS_LEFTY;
			} else if (up == "RIGHTX") {
				idx = SDL_GAMEPAD_AXIS_RIGHTX;
			} else if (up == "RIGHTY") {
				idx = SDL_GAMEPAD_AXIS_RIGHTY;
			} else if (up == "LT") {
				idx     = SDL_GAMEPAD_AXIS_LEFT_TRIGGER;
				trigger = true;
			} else if (up == "RT") {
				idx     = SDL_GAMEPAD_AXIS_RIGHT_TRIGGER;
				trigger = true;
			}
			if (idx < 0) {
				return false;
			}
			// A virtual trigger axis runs from its minimum (released) up.
			int raw = std::clamp(value, -32768, 32767);
			if (trigger && value <= 0) {
				raw = -32768;
			}
			return SDL_SetJoystickVirtualAxis(s.test_joy, idx, static_cast<Sint16>(raw));
		}

		std::string state() {
			State&             s = st();
			std::ostringstream o;
			o << "cursor=" << Mouse::mouse()->get_mousex() << ',' << Mouse::mouse()->get_mousey() << " click=" << s.click_on
			  << " snap=" << s.snap_on << " lt=" << s.lt_down << " rt=" << s.rt_down << " auto=" << s.auto_target
			  << " target=" << s.target << " active=" << s.active << " lastpad=" << s.last_pad;
			Game_window* gw = Game_window::get_instance();
			o << " can_act=" << gw->main_actor_can_act() << " charmed_ok=" << gw->main_actor_can_act_charmed()
			  << " dont_move=" << gw->main_actor_dont_move() << " combat=" << gw->in_combat();
			return o.str();
		}

		namespace {
			int               marked_cx = -1;
			int               marked_cy = -1;
			Tile_coord        marked_avatar;
			Game_object_weak  spawned;
			Tile_coord        spawned_at;
			std::vector<long> monsters;    // NPC numbers, in spawn order.
		}    // namespace

		bool give(int shape, int frame) {
			Game_window* gwin = Game_window::get_instance();
			Actor*       av   = gwin->get_main_actor();
			if (!av) {
				return false;
			}
			Game_object_shared obj = gwin->get_map()->create_ireg_object(shape, frame);
			return obj && av->add(obj.get(), true);
		}

		bool spawn_object(int shape, int frame, int dx, int dy) {
			Game_window* gwin = Game_window::get_instance();
			Actor*       av   = gwin->get_main_actor();
			if (!av) {
				return false;
			}
			Game_object_shared obj = gwin->get_map()->create_ireg_object(shape, frame);
			if (!obj) {
				return false;
			}
			const Tile_coord at = av->get_tile();
			obj->move(at.tx + dx, at.ty + dy, at.tz);
			spawned    = weak_from_obj(obj.get());
			spawned_at = obj->get_tile();
			gwin->paint();
			return true;
		}

		// A loose item on a tile near the Avatar that the Avatar can reach and that no other
		// object covers at its centre, so a click there picks it.
		bool spawn_object_clear(int shape, int frame) {
			Game_window* gwin = Game_window::get_instance();
			Actor*       av   = gwin->get_main_actor();
			if (!av) {
				return false;
			}
			const Tile_coord at = av->get_tile();
			for (int r = 1; r <= 4; r++) {
				for (int dy = -r; dy <= r; dy++) {
					for (int dx = -r; dx <= r; dx++) {
						if (std::max(std::abs(dx), std::abs(dy)) != r) {
							continue;
						}
						Game_object_shared obj = gwin->get_map()->create_ireg_object(shape, frame);
						if (!obj) {
							return false;
						}
						obj->move(at.tx + dx, at.ty + dy, at.tz);
						int x = 0;
						int y = 0;
						centre_of(obj.get(), x, y);
						if (on_screen(gwin->get_shape_rect(obj.get())) && gwin->find_object(x, y) == obj.get()
							&& Fast_pathfinder_client::is_grabable(av, obj.get())) {
							spawned    = weak_from_obj(obj.get());
							spawned_at = obj->get_tile();
							gwin->paint();
							std::cout << "MUI-TEST info pad item " << shape << " at offset " << dx << ',' << dy << std::endl;
							return true;
						}
						obj->remove_this();
					}
				}
			}
			return false;
		}

		bool spawn_monster(int dx, int dy) {
			Game_window* gwin = Game_window::get_instance();
			Actor*       av   = gwin->get_main_actor();
			if (!av) {
				return false;
			}
			// The first shape that is a monster.
			int shape = -1;
			for (int n = 150; n < 1024 && shape < 0; n++) {
				if (ShapeID::get_info(n).get_monster_info() && ShapeID::get_info(n).is_npc()) {
					shape = n;
				}
			}
			if (shape < 0) {
				return false;
			}
			const Tile_coord   at = av->get_tile();
			const Tile_coord   to(at.tx + dx, at.ty + dy, at.tz);
			Game_object_shared m = Monster_actor::create(shape, to, Schedule::stand, static_cast<int>(Actor::chaotic));
			Actor*             a = m ? m->as_actor() : nullptr;
			if (!a) {
				return false;
			}
			monsters.push_back(actor_id(a));
			gwin->paint();
			return true;
		}

		bool cursor_to_object() {
			Game_object_shared obj = spawned.lock();
			if (!obj) {
				return false;
			}
			int x = 0;
			int y = 0;
			centre_of(obj.get(), x, y);
			put_cursor(x, y);
			Game_object* under = Game_window::get_instance()->find_object(x, y);
			std::cout << "MUI-TEST info pad object at " << x << ',' << y
					  << " under cursor: " << (under ? under->get_shapenum() : -1) << " wanted " << obj->get_shapenum()
					  << std::endl;
			return under == obj.get();
		}

		bool cursor_to_avatar() {
			int x = 0;
			int y = 0;
			centre_of(Game_window::get_instance()->get_main_actor(), x, y);
			put_cursor(x, y);
			return true;
		}

		bool object_in_pack() {
			Game_object_shared obj = spawned.lock();
			return obj && obj->get_owner() == Game_window::get_instance()->get_main_actor();
		}

		void mark_cursor() {
			marked_cx = Mouse::mouse()->get_mousex();
			marked_cy = Mouse::mouse()->get_mousey();
		}

		void mark_avatar() {
			marked_avatar = Game_window::get_instance()->get_main_actor()->get_tile();
		}

		bool cursor_moved() {
			return marked_cx != Mouse::mouse()->get_mousex() || marked_cy != Mouse::mouse()->get_mousey();
		}

		bool avatar_moved() {
			const Tile_coord now = Game_window::get_instance()->get_main_actor()->get_tile();
			return now.tx != marked_avatar.tx || now.ty != marked_avatar.ty;
		}

		bool waiting_for_click() {
			return g_waiting_for_click;
		}

		bool object_moved() {
			Game_object_shared obj = spawned.lock();
			if (!obj) {
				return false;
			}
			const Tile_coord now = obj->get_tile();
			return now.tx != spawned_at.tx || now.ty != spawned_at.ty;
		}

		long target_index() {
			const long id = st().target;
			for (size_t i = 0; i < monsters.size(); i++) {
				if (monsters[i] == id) {
					return static_cast<long>(i);
				}
			}
			return -1;
		}

		void set_enabled(bool on) {
			ensure_loaded();
			if (!on) {
				release_held();
			}
			st().on = on;
		}

		bool cursor_on_last_target() {
			State& s = st();
			if (s.target < 0) {
				return false;
			}
			return std::abs(Mouse::mouse()->get_mousex() - s.target_x) <= 1
				   && std::abs(Mouse::mouse()->get_mousey() - s.target_y) <= 1;
		}
	}    // namespace Test
}    // namespace Controller
