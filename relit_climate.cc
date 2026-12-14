/*
 *  relit_climate.cc - The calendar and the moons for the Relit lighting
 *
 *  Copyright (C) 2026  Britannia Relit (adopted from f2fdb21 gamerend.cc, GPL-2.0-or-later)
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

#include "game.h"
#include "gamewin.h"
#include "relit/lightrender.h"
#include "relit_data.h"

#include <algorithm>
#include <cmath>

namespace {
	constexpr double tau = 6.283185307179586;
}    // namespace

// (Changed from f2fdb21: the constants are hd_lights.txt rows, relit_data.h.)
void Climate::sun_for(double minutes, float& day_length, float& peak) {
	const Relit_data::Calendar& c   = Relit_data::get().calendar;
	const double                doy = std::fmod(minutes / (60.0 * 24) + c.start_day, double(c.year_days));
	const float                 summer = float(std::cos(tau * (doy / c.year_days - c.summer_phase)));
	day_length = c.day_mid + c.day_amp * summer;    // 4:15-21:45 at midsummer, 8:30-17:30 at midwinter.
	peak       = c.peak_mid + c.peak_amp * summer;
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
	return gwin && GAME_BG && gwin->shows_hd_weather() && Light_frame::get().seasons;
}
