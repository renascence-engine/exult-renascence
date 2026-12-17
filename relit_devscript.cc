/*
 *  relit_devscript.cc - The scene scripts of the Relit comparison harness (test builds only)
 *
 *  Copyright (C) 2026  Britannia Relit (adopted from f2fdb21 devscript.cc, GPL-2.0-or-later)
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

/*
 *  Set EXULT_DEV_SCRIPT to ';'-separated commands and a test build (made with RELIT_CAPTURE_SHIM) runs them in order
 *  once a game is going, as Britannia Relit's dev script does (v0.2.1 devscript.cc).  Only the commands the scene
 *  scripts (tools/sir/relit-scenes/scripts) use are here:
 *
 *    wait <ms>             Pause the script (the game's clock: EXULT_SHIM_STEP_MS).
 *    tp <x> <y> [z]        Teleport the party to a tile.
 *    track <n>             Log the camera, the Avatar and the frame timers for n frames (bench-5080.sh).
 *    walkto <x> <y> [z]    The Avatar walks there.
 *    time <hour> [min]     Advance the clock to that time of day.
 *    weather <kind> [min]  rain (gentle), storm, snow, blizzard (snow on a gale), fog, lightning, clear (and the
 *                          seasons' weather quiet), auto (as the seasons have it).
 *    seasons <0|1>         The lighting's seasons off or on.
 *    date <season> <day>   Go to that day of a season (spring, summer, autumn, winter); the time stays.
 *    climate               The seasons' weather and ground where the Avatar is, to the log.
 *    wetness <0-1>         How wet things are (and the ground held as it is).
 *    snowcover <0-1>       How deep the snow lies (and the ground held).
 *    ice <0-1>             Puddles frozen over (and the ground held).
 *    gale <0-1|auto>       The wind held, or as the weather has it.
 *    overcast <0-1|auto>   The cloud cover held, or as the weather has it.
 *    sea on|off|reset|debug <n>|swell <a|auto>   The sea simulation (not ported yet: only the switch).
 *    fx <name> on|off      One of the lighting's effects (names as in the config).
 *    clouds <0-3>          Cloud shadows as the weather has them, none, a few, many.
 *    god on|off            The party comes to no harm (and is healed first).
 *    effect <sprite> [dx dy [reps]]   A sprite effect near the Avatar (looping, harmless).
 *    hit [kind [heavy [npc#]]]        The Avatar is struck (kind: Impact::Kind, 0 glances off), by that NPC.
 *    scorch [radius dx dy] The ground scorched by the Avatar's tile (offset dx dy).
 *    unplaced <npc>        That NPC joins the party carrying a lit light, taken off the map (a position that is invalid).
 *    skippass <mask>       Leave out screen passes (1 water, 2 air, 4 post).
 *    view <n>              The lighting's debug view.
 *    spawn <shape> [n]     Hostile creatures a few tiles from the Avatar, fighting (the fight scene).
 *    roofmap [radius]      The roofed tiles round the Avatar, to the log.
 *    shot <path>           A screenshot.
 *    still on|off          No walking or sleeping NPCs, no animation (the time queue stops).
 *    shimclock <ms>        Move the held clock the lighting reads.
 *    dump <dir>            Every input and pass target of one frame, a manifest, and final.png.
 *    quit                  Leave at once.
 *
 *  Without RELIT_CAPTURE_SHIM this file is empty, so a release build has no dev script.
 */
#ifdef HAVE_CONFIG_H
#	include <config.h>
#endif

#ifdef RELIT_CAPTURE_SHIM
#	include "actors.h"
#	include "cheat.h"
#	include "chunks.h"
#	include "effects.h"
#	include "gameclk.h"
#	include "gamemap.h"
#	include "gamerend.h"
#	include "gamewin.h"
#	include "monsters.h"
#	include "mouse.h"
#	include "party.h"
#	include "relit/lightrender.h"
#	include "relit_climate.h"
#	include "relit_data.h"
#	include "relit_shim.h"
#	include "schedule.h"

#	include <algorithm>
#	include <cstdlib>
#	include <deque>
#	include <iostream>
#	include <memory>
#	include <sstream>
#	include <string>

#	define SDL_GetTicks Relit_shim::game_ticks    // (Test build: the game clock, see relit_shim.h.)

namespace {
	std::deque<std::string> commands;
	bool                    loaded       = false;
	Uint64                  resume       = 0;    // Don't run before this tick.
	int                     track_frames = 0;    // 'track': frames still to log.

	void parse(const std::string& text) {
		std::istringstream in(text);
		std::string        cmd;
		while (std::getline(in, cmd, ';')) {
			const auto start = cmd.find_first_not_of(" \t\n");
			const auto end   = cmd.find_last_not_of(" \t\n");
			if (start != std::string::npos) {
				commands.push_back(cmd.substr(start, end - start + 1));
			}
		}
	}

	bool active() {
		if (!loaded) {
			loaded = true;
			if (const char* text = SDL_getenv("EXULT_DEV_SCRIPT")) {
				parse(text);
			}
		}
		return !commands.empty();
	}

	// Map of roofed tiles around the Avatar ('#' roofed, '.' open, '@' Avatar; while inside, the lighting's 'r' rooms
	// and 'w' their walls).
	void print_roof_map(Game_window* gwin, int radius) {
		const Tile_coord   av = gwin->get_main_actor()->get_tile();
		const Light_frame& f  = Light_frame::get();
		for (int dy = -radius; dy <= radius; dy++) {
			std::string row;
			for (int dx = -radius; dx <= radius; dx++) {
				const int  tx    = (av.tx + dx + c_num_tiles) % c_num_tiles;
				const int  ty    = (av.ty + dy + c_num_tiles) % c_num_tiles;
				Map_chunk* chunk = gwin->get_map()->get_chunk(tx / c_tiles_per_chunk, ty / c_tiles_per_chunk);
				const int  roof  = chunk->is_roof(tx % c_tiles_per_chunk, ty % c_tiles_per_chunk, av.tz);
				const int  i     = (tx - f.roof_tx + c_num_tiles) % c_num_tiles;
				const int  j     = (ty - f.roof_ty + c_num_tiles) % c_num_tiles;
				int        room  = 0;
				if (i < Light_frame::roof_map_w && j < Light_frame::roof_map_h && !f.roof_map.empty()) {
					const int c = f.roof_map[size_t(Light_frame::roof_map_bytes * (j * Light_frame::roof_map_w + i) + 1)];
					room        = c < 255 ? c >> 6 : 0;
				}
				row += dx == 0 && dy == 0 ? '@' : room == 2 ? 'r' : room == 1 ? 'w' : roof < 31 ? '#' : '.';
			}
			std::cout << "[dev]   " << row << std::endl;
		}
	}

	// The game day (closest to 'day') that's the given day of a season (0 spring to 3 winter): Climate::day_for of
	// v0.2.1, on the calendar of hd_lights.txt.
	int day_for(int day, int season, int in_season) {
		const Relit_data::Calendar& c      = Relit_data::get().calendar;
		const int                   target = season * c.season_days + std::clamp(in_season, 1, c.season_days) - 1;
		int                         delta  = target - (day + c.start_day) % c.year_days;
		if (delta > c.year_days / 2) {
			delta -= c.year_days;
		} else if (delta <= -c.year_days / 2) {
			delta += c.year_days;
		}
		const int result = day + delta;
		return result < 0 ? result + c.year_days : result;
	}

	// The frame as shown (no cursor), to 'path'.
	void screenshot(Game_window* gwin, const std::string& path) {
		Mouse::mouse()->hide();
		gwin->paint();
		SDL_IOStream* dst = SDL_IOFromFile(path.c_str(), "wb");
		if (!dst || !gwin->get_win()->screenshot(dst, false)) {
			std::cerr << "[dev] screenshot to '" << path << "' failed" << std::endl;
		}
		Mouse::mouse()->show();
	}

	// Run one command; returns how long to wait before the next (ms).
	Uint64 run(const std::string& line) {
		Game_window*       gwin = Game_window::get_instance();
		std::istringstream in(line);
		std::string        cmd;
		in >> cmd;
		std::cout << "[dev] " << line << std::endl;
		if (cmd == "wait") {
			Uint64 ms = 0;
			in >> ms;
			return ms;
		} else if (cmd == "track") {    // track <n>: log the camera, the Avatar and the timers for n presented frames.
			in >> track_frames;
			return 0;
		} else if (cmd == "tp") {
			int x = 0;
			int y = 0;
			int z = 0;
			in >> x >> y >> z;
			gwin->teleport_party(Tile_coord(x, y, z), true);
			return 300;
		} else if (cmd == "walkto") {    // walkto <x> <y> [z]: the Avatar walks there (steps hatch eggs; a tp does not).
			Tile_coord dest(0, 0, 0);
			in >> dest.tx >> dest.ty >> dest.tz;
			Actor* av = gwin->get_main_actor();
			if (!av->walk_path_to_tile(dest, gwin->get_std_delay(), 0, 1)) {
				std::cout << "[dev] walkto: no path to " << dest.tx << " " << dest.ty << " " << dest.tz << std::endl;
			}
			return 100;
		} else if (cmd == "time") {
			int hour   = 0;
			int minute = 0;
			in >> hour >> minute;
			Game_clock* clock   = gwin->get_clock();
			const int   now     = clock->get_hour() * 60 + clock->get_minute();
			const int   target  = hour * 60 + minute;
			const int   advance = (target - now + 24 * 60) % (24 * 60);
			if (advance) {
				clock->increment(advance);
			}
			gwin->set_all_dirty();
			return 100;
		} else if (cmd == "weather") {
			// Start weather as the game does: rain (gentle), storm, snow, blizzard, fog or lightning, lasting some
			// game minutes.  (From v0.2.1; this engine's Storm_effect and Snowstorm_effect take the same flags.)
			std::string kind;
			int         minutes = 60;
			in >> kind >> minutes;
			Effects_manager* eman = gwin->get_effects();
			if (kind == "rain") {
				eman->add_effect(std::make_unique<Storm_effect>(minutes, 0, nullptr, false));
			} else if (kind == "storm") {
				eman->add_effect(std::make_unique<Storm_effect>(minutes, 0));
			} else if (kind == "snow") {
				eman->add_effect(std::make_unique<Snowstorm_effect>(minutes, 0));
			} else if (kind == "blizzard") {    // (Snow on a gale: the lighting's.)
				eman->add_effect(std::make_unique<Snowstorm_effect>(minutes, 0, nullptr, true));
			} else if (kind == "fog") {
				eman->add_effect(std::make_unique<Fog_effect>(minutes, 0));
			} else if (kind == "lightning") {
				eman->add_effect(std::make_unique<Lightning_effect>(minutes, 0));
			} else if (kind == "clear") {    // (The seasons' weather too, as the test window's Clear.)
				eman->remove_weather_effects();
				Climate::get().quiet = true;
			} else if (kind == "auto") {    // As the seasons have it.
				eman->remove_weather_effects();
				Climate::get().quiet = false;
			}
			return 100;
		} else if (cmd == "seasons") {    // seasons <0|1>: the seasons off or on (not saved).
			int on = 1;
			in >> on;
			Light_frame::get().seasons = on != 0;
			return 1;
		} else if (cmd == "date") {    // date <spring|summer|autumn|winter> <day>: go to that day (the time stays).
			std::string season;
			int         in_season = 1;
			in >> season >> in_season;
			static const char* const names[] = {"spring", "summer", "autumn", "winter"};
			for (int i = 0; i < 4; i++) {
				if (season == names[i]) {
					Game_clock* clock = gwin->get_clock();
					clock->set_day(day_for(clock->get_day(), i, in_season));
					std::cout << "[dev] date " << names[i] << " " << in_season << " (day " << clock->get_day() << ")" << std::endl;
				}
			}
			gwin->set_all_dirty();
			return 50;
		} else if (cmd == "climate") {    // climate: the seasons' weather where the Avatar is, now.
			const Tile_coord      at  = gwin->get_main_actor()->get_tile();
			const Game_clock*     clk = gwin->get_clock();
			const Climate::Sky    sky = Climate::sample(at.tx, at.ty, clk->get_total_minutes());
			const Climate::Ground g   = Climate::ground_at(at.tx, at.ty, clk->get_total_minutes());
			std::cout << "[dev] climate day " << clk->get_day() << " " << clk->get_hour() << ":" << clk->get_minute() << " cloud "
					  << sky.cloud << " rain " << sky.rain << " snow " << sky.snow << " fog " << sky.fog << " storm " << sky.storm
					  << " gale " << sky.gale << " temp " << sky.temp << " ground wet " << g.wet << " snow " << g.snow << " ice "
					  << g.ice << " active " << Climate::active() << std::endl;
			return 1;
		} else if (cmd == "wetness") {    // wetness <0-1>: how wet things are.
			in >> Light_frame::get().wetness;
			Light_frame::get().ground_held = true;
			gwin->set_all_dirty();
			return 50;
		} else if (cmd == "snowcover") {    // snowcover <0-1>
			in >> Light_frame::get().snow_cover;
			Light_frame::get().ground_held = true;
			gwin->set_all_dirty();
			return 50;
		} else if (cmd == "ice") {    // ice <0-1>: puddles frozen over (and the ground held, as wetness).
			in >> Light_frame::get().ice;
			Light_frame::get().ground_held = true;
			gwin->set_all_dirty();
			return 50;
		} else if (cmd == "gale") {    // gale <0-1|auto>: the wind held (eased to it), or as the weather has it.
			std::string v;
			in >> v;
			Light_frame::get().gale_held = v == "auto" ? -1.0f : std::clamp(std::strtof(v.c_str(), nullptr), 0.0f, 1.0f);
			return 50;
		} else if (cmd == "overcast") {    // overcast <0-1|auto>: the cloud cover held, or as the weather has it.
			std::string v;
			in >> v;
			Light_frame::get().overcast_held = v == "auto" ? -1.0f : std::clamp(std::strtof(v.c_str(), nullptr), 0.0f, 1.0f);
			return 50;
		} else if (cmd == "sea") {    // sea on|off|reset, sea debug <n>, sea swell <a|auto>
			std::string a;
			in >> a;
			Light_frame& f = Light_frame::get();
			if (a == "debug") {
				in >> f.sea_debug;
			} else if (a == "swell") {
				std::string v;
				in >> v;
				f.sea_swell = v == "auto" ? -1.0f : std::stof(v);
			} else if (a == "reset") {
				f.sea_reset = true;
			} else if (a == "dump") {
				in >> f.sea_dump;
			} else {
				f.sea_sim = a != "off";
			}
			gwin->set_all_dirty();
			return 50;
		} else if (cmd == "fx") {    // fx <name> on|off: one of the lighting's effects (names as in the config).
			std::string name;
			std::string state;
			in >> name >> state;
			Light_frame& f = Light_frame::get();
			for (int i = 0; i < Light_frame::Fx_count; i++) {
				if (name == Light_frame::effect_keys[i]) {
					f.effect_on[i] = state != "off";
				}
			}
			gwin->set_all_dirty();
			return 50;
		} else if (cmd == "clouds") {    // clouds <0-3>: as the weather has them, none, a few, many.
			in >> Light_frame::get().cloud_mode;
			return 50;
		} else if (cmd == "god") {    // god on|off: the party comes to no harm (and is healed first).
			std::string state;
			in >> state;
			const bool on = state != "off";
			cheat.set_god(on);
			if (on) {
				Actor*    party[9];
				const int cnt = gwin->get_party(party, 1);
				for (int i = 0; i < cnt; i++) {
					party[i]->set_property(Actor::health, party[i]->get_property(Actor::strength));
					party[i]->clear_flag(Obj_flags::poisoned);
				}
			}
			std::cout << "[dev] god mode " << (on ? "on" : "off") << std::endl;
			return 50;
		} else if (cmd == "effect") {    // effect <sprite> [dx dy [reps]]: a sprite effect near the Avatar (looping, harmless).
			int sprite = 1;
			int dx     = 0;
			int dy     = 0;
			int reps   = 40;
			in >> sprite >> dx >> dy >> reps;
			Tile_coord t = gwin->get_main_actor()->get_tile();
			t.tx += dx;
			t.ty += dy;
			gwin->get_effects()->add_effect(std::make_unique<Sprites_effect>(sprite, t, 0, 0, 0, 0, reps));
			return 50;
		} else if (cmd == "hit") {    // hit [kind [heavy [npc#]]]: the Avatar is struck (kind: Impact::Kind, 0 glances off), by
									  // that NPC (the spray flies away from them).
			int kind  = 1;
			int heavy = 0;
			int from  = -1;
			in >> kind >> heavy >> from;
			Game_render::note_impact(gwin->get_main_actor(), kind, from >= 0 ? gwin->get_npc(from) : nullptr, heavy != 0);
			return 0;
		} else if (cmd == "scorch") {    // scorch [radius dx dy]: the ground scorched by the Avatar.
			float radius = 1.5f;
			int   dx     = 2;
			int   dy     = 0;
			in >> radius >> dx >> dy;
			Game_render::note_scorch(gwin->get_main_actor()->get_tile() + Tile_coord(dx, dy, 0), radius);
			return 0;
		} else if (cmd == "unplaced") {    // unplaced <npc>: that NPC joins the party carrying a lit light, off the map.
			int num = -1;
			in >> num;
			Actor* npc = num > 0 ? gwin->get_npc(num) : nullptr;
			if (npc) {
				gwin->get_party_man()->add_to_party(npc);
				npc->add_light_source(3);
				npc->remove_this();    // Off the map, as a party member away from it is: its position is invalid.
				std::cout << "[dev] npc " << num << " unplaced: invalid " << npc->is_pos_invalid() << " light "
						  << npc->get_light_source() << std::endl;
			}
			return 50;
		} else if (cmd == "skippass") {    // skippass <mask>: leave out screen passes for timing (1 water, 2 air, 4 post).
			in >> Light_frame::get().skip_passes;
			gwin->set_all_dirty();
			return 50;
		} else if (cmd == "view") {
			in >> Light_frame::get().view;
			gwin->set_all_dirty();
			return 50;
		} else if (cmd == "spawn") {    // spawn <shape> [n]: hostile creatures a few tiles from the Avatar, fighting.
			int shape = -1;
			int n     = 1;
			in >> shape >> n;
			const Tile_coord av = gwin->get_main_actor()->get_tile();
			for (int i = 0; shape >= 0 && i < n; i++) {
				const Tile_coord at(av.tx + 5 + (i % 3) * 2, av.ty - 2 + (i / 3) * 2, av.tz);
				Monster_actor::create(shape, at, Schedule::combat, static_cast<int>(Actor::evil), true, true);
			}
			gwin->set_all_dirty();
			return 100;
		} else if (cmd == "roofmap") {
			int radius = 12;
			in >> radius;
			print_roof_map(gwin, radius);
			return 0;
		} else if (cmd == "shot") {
			std::string path;
			in >> path;
			screenshot(gwin, path);
			return 50;
		} else if (cmd == "still") {    // still on|off: no walking or sleeping NPCs, no wildlife (the time queue stops).
			std::string word;
			in >> word;
			Relit_shim::State& sh = Relit_shim::state();
			Light_frame&       lf = Light_frame::get();
			const bool         on = word != "off";
			if (on && !sh.wildlife_held) {
				sh.wildlife_was_on                     = lf.effect_on[Light_frame::Fx_wildlife];
				lf.effect_on[Light_frame::Fx_wildlife] = false;
				sh.wildlife_held                       = true;
			} else if (!on && sh.wildlife_held) {
				lf.effect_on[Light_frame::Fx_wildlife] = sh.wildlife_was_on;
				sh.wildlife_held                       = false;
			}
			sh.still = on;
			gwin->set_all_dirty();
			return 50;
		} else if (cmd == "shimclock") {    // shimclock <ms>: move the held clock the lighting reads.
			Uint64 ms = 0;
			in >> ms;
			Relit_shim::state().clock_ms = ms;
			gwin->set_all_dirty();
			return 50;
		} else if (cmd == "dump") {    // dump <dir>: every input and pass target of one frame, a manifest, and final.png.
			std::string dir;
			in >> dir;
			if (!Relit_shim::begin_dump(dir)) {
				return 0;
			}
			Light_frame::get().sea_reset = true;    // (The sea starts afresh, so it doesn't depend on the frames before.)
			gwin->set_all_dirty();
			const std::string png = dir + "/final.png";
			screenshot(gwin, png);
			Relit_shim::note_file("final", png);
			Relit_shim::end_dump();
			return 50;
		} else if (cmd == "quit") {
			std::cout << "[dev] quitting" << std::endl;
			std::_Exit(0);
		}
		std::cerr << "[dev] unknown command: " << line << std::endl;
		return 0;
	}
}    // namespace

void Relit_dev_script_tick() {
	static bool running = false;    // Commands can show frames themselves.
	if (track_frames > 0) {
		// (As the reference's, in the same layout for bench_5080_stats.py; it has no superchunk, land or re-sort
		// counts here, so those are 0.)
		Game_window*            gw   = Game_window::get_instance();
		const Relit_shim::Prof& prof = Relit_shim::prof();
		const Actor*            av   = gw->get_main_actor();
		track_frames--;
		std::cout << "[track] " << SDL_GetTicks() << " cam " << prof.cam_x << " " << prof.cam_y << " av " << prof.av_x << " "
				  << prof.av_y << " us " << prof.logic << " " << prof.paint << " " << prof.lights << " " << prof.present << " tile "
				  << (av ? av->get_tile().tx : 0) << " frame " << (av ? av->get_framenum() : 0) << " reads 0 0 land 0 resorts 0 0"
				  << std::endl;
	}
	if (running || !active() || !Game_window::get_instance()->get_main_actor()) {
		return;
	}
	running = true;
	while (!commands.empty() && SDL_GetTicks() >= resume) {
		const std::string cmd = commands.front();
		commands.pop_front();
		resume = SDL_GetTicks() + run(cmd);
	}
	running = false;
}
#endif
