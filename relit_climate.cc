/*
 *  relit_climate.cc - The calendar and the moons for the Relit lighting
 *
 *  Copyright (C) 2026  Britannia Relit (adopted from f2fdb21 climate.cc, GPL-2.0-or-later)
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

#include "relit_climate.h"

#include "chunks.h"
#include "chunkter.h"
#include "effects.h"
#include "game.h"
#include "gamemap.h"
#include "gamewin.h"
#include "relit/hdlights.h"
#include "relit/lightrender.h"
#include "relit_climate_core.h"
#include "relit_data.h"

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <memory>

namespace {
	/*
	 *  How much of the ground round a tile is ground that's always snow and ice (hd_lights.txt 'snow': Serpent Isle's
	 *  north), 0-1: it never thaws there.  (The last place asked about is kept.)  From climate.cc (v0.2.1) Frozen_at.
	 */
	float Frozen_at(double tx, double ty) {
		static int   at_x = -100000;
		static int   at_y = -100000;
		static int   game = -1;
		static float kept = 0;
		Game_window* gwin = Game_window::get_instance();
		Game_map*    map  = gwin ? gwin->get_map() : nullptr;
		if (!map) {
			return 0;
		}
		const int qx = int(std::floor(tx / 8));
		const int qy = int(std::floor(ty / 8));
		if (qx == at_x && qy == at_y && game == int(Game::get_game_type())) {
			return kept;
		}
		at_x                   = qx;
		at_y                   = qy;
		game                   = int(Game::get_game_type());
		Hd_object_table& table = Hd_object_table::get();
		int              snow  = 0;
		int              all   = 0;
		for (int dy = -24; dy <= 24; dy += 6) {
			for (int dx = -24; dx <= 24; dx += 6) {
				const int x = (qx * 8 + 4 + dx + c_num_tiles) % c_num_tiles;
				const int y = (qy * 8 + 4 + dy + c_num_tiles) % c_num_tiles;
				// (From the map's terrain itself: far from the party, the chunk there hasn't been read.)
				const Chunk_terrain* terrain
						= Game_map::get_terrain(map->get_terrain_num(x / c_tiles_per_chunk, y / c_tiles_per_chunk));
				if (!terrain) {
					continue;
				}
				const ShapeID flat = terrain->get_flat(x % c_tiles_per_chunk, y % c_tiles_per_chunk);
				all++;
				snow += !flat.is_invalid() && table.is_snow(flat.get_shapenum()) ? 1 : 0;
			}
		}
		kept = all ? Relit_climate_core::smoothstep(0.06f, 0.3f, float(snow) / float(all)) : 0.0f;
		return kept;
	}
}    // namespace

// (Changed from f2fdb21: the constants are hd_lights.txt rows, relit_data.h.)
void Climate::sun_for(double minutes, float& day_length, float& peak) {
	Relit_climate_core::sun_for(Relit_data::get().calendar, minutes, day_length, peak);
}

int Climate::lunar_day(int day) {
	const Relit_data::Moons& m = Relit_data::get().moons;
	return ((day + m.lunar_start) % m.lunar_days + m.lunar_days) % m.lunar_days + 1;
}

int Climate::moon_phase(int moon, int dom) {
	const Relit_data::Moons& m = Relit_data::get().moons;
	if (moon == 0) {
		return std::max(0, (dom + m.trammel[1]) % m.trammel[0] - m.trammel[2]);
	}
	return m.felucca[size_t((dom - 1) % int(m.felucca.size()))];
}

void Climate::moons_for(double minutes, float phase[2], int held_dom) {
	// Days since noon of day 0: the phase of each day at its noon, and
	// straight on from one to the next.
	const double days = minutes / (60.0 * 24) - 0.5;
	const int    day  = int(std::floor(days));
	const float  t    = held_dom > 0 ? 0.0f : float(days - day);
	const int    dom0 = held_dom > 0 ? held_dom : lunar_day(day);
	const int    dom1 = held_dom > 0 ? held_dom : lunar_day(day + 1);
	for (int moon = 0; moon < 2; moon++) {
		const int from = moon_phase(moon, dom0);
		const int on   = (moon_phase(moon, dom1) - from + 8) % 8;    // (7 to 0: one on.)
		phase[moon]    = std::fmod((from + on * t) / 8.0f, 1.0f);
	}
}

Climate& Climate::get() {
	static Climate climate;
	return climate;
}

bool Climate::active() {
	const Game_window* gwin = Game_window::get_instance();
	return gwin && (GAME_BG || GAME_SI) && gwin->shows_hd_weather() && Light_frame::get().seasons;
}

// From climate.cc (v0.2.1); the arithmetic is in relit_climate_core.h.
Climate::Sky Climate::sample(double tx, double ty, double minutes) {
	return Relit_climate_core::sample(Relit_data::get(), Frozen_at, tx, ty, minutes);
}

Climate::Ground Climate::ground_at(double tx, double ty, double minutes) {
	return Relit_climate_core::ground_at(Relit_data::get(), Frozen_at, tx, ty, minutes);
}

void Climate::update(int tx, int ty, double minutes) {
	sky = sample(tx, ty, minutes);
	if (quiet) {    // (The test window's weather instead.)
		const float temp = sky.temp;
		sky              = Sky();
		sky.temp         = temp;
	}
	// The ground: worked out afresh each game hour (or on going somewhere else), and between the hour's start and end
	// in between.
	const Relit_data& data = Relit_data::get();
	const long        hour = long(std::floor(minutes / 60));
	if (hour != ground_hour || std::abs(tx - ground_tx) > 48 || std::abs(ty - ground_ty) > 48) {
		hour_from = ground_at(tx, ty, hour * 60.0);
		hour_to   = hour_from;
		Relit_climate_core::step(data.calendar, hour_to, sample(tx, ty, hour * 60.0 + 30), hour * 60.0 + 30);
		ground_hour = hour;
		ground_tx   = tx;
		ground_ty   = ty;
	}
	const float t = std::clamp(float(minutes / 60 - double(hour)), 0.0f, 1.0f);
	grd.wet       = hour_from.wet + (hour_to.wet - hour_from.wet) * t;
	grd.snow      = hour_from.snow + (hour_to.snow - hour_from.snow) * t;
	grd.ice       = hour_from.ice + (hour_to.ice - hour_from.ice) * t;
	// Thunder: now and then in a storm, more often the worse it is.  (By the clock on the wall too: a night that goes
	// by in seconds, slept through, would flash many times a second.)  The flash is the engine's own Lightning_effect.
	const long          minute = long(minutes);
	const unsigned long now    = Game::get_ticks();
	if (minute != lightning_checked && (now - lightning_at >= 3000 || now < lightning_at)) {
		lightning_checked = minute;
		lightning_at      = now;
		if (!quiet && sky.storm > 0.5f && std::rand() % 100 < int(55 * sky.storm)) {
			Game_window::get_instance()->get_effects()->add_effect(std::make_unique<Lightning_effect>(1, std::rand() % 4000));
		}
	}
}
