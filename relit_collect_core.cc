/*
 *  relit_collect_core.cc - Pure steps of the Relit light collection
 *
 *  Copyright (C) 2026  Britannia Relit (adopted from f2fdb21 gamerend.cc, GPL-2.0-or-later)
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

#include "relit_collect.h"

#include <algorithm>
#include <cmath>
#include <tuple>

bool Relit_openings_full(const std::vector<Opening>& openings) {
	return openings.size() >= relit_max_openings;
}

bool Relit_add_window_opening(std::vector<Opening>& openings, const Opening& o) {
	bool same = false;
	for (Opening& p : openings) {
		if (p.window && p.in_x == o.in_x && p.in_y == o.in_y && std::abs(p.x - o.x) < 10.0f && std::abs(p.y - o.y) < 10.0f
			&& std::abs(p.z - o.z) < 8.0f) {
			p.let_in = std::min(p.let_in, o.let_in);
			same     = true;
		}
	}
	if (!same) {
		openings.push_back(o);
	}
	return !same;
}

void Relit_sort_lights(std::vector<Point_light>& lights, int ax, int ay) {
	// Nearest first: those cast shadows, and the renderer may drop the rest.
	// (Those that cast none come after the rest, so the lamps and fires
	// keep their shadows: a fire indoors without its shadow lights up the
	// roof and the street.)
	auto dist2 = [ax, ay](const Point_light& l) {
		const float dx = l.x - l.z - ax;
		const float dy = l.y - l.z - ay;
		return dx * dx + dy * dy;
	};
	std::stable_sort(lights.begin(), lights.end(), [&](const Point_light& a, const Point_light& b) {
#ifdef RELIT_CAPTURE_SHIM
		if (a.shadow == b.shadow && dist2(a) == dist2(b)) {    // (Test build: ties broken the same way every run.)
			return std::make_tuple(a.x, a.y, a.z) < std::make_tuple(b.x, b.y, b.z);
		}
#endif
		return a.shadow != b.shadow ? a.shadow : dist2(a) < dist2(b);
	});
}

int Relit_roof_above_shown(int roof, int skip_lift, int hidden, int next_roof) {
	if (roof >= skip_lift) {
		return roof;
	}
	const int over = hidden >= 0 ? hidden : next_roof;
	return over != 255 ? over : roof;
}

int Relit_dungeon_roof(int hidden) {
	return hidden >= 0 ? hidden : 255;
}

bool Relit_roof_map_stale(
		int lift, bool inside, int skip_lift, bool dungeon, int old_lift, bool old_inside, int old_skip_lift, bool old_dungeon) {
	return lift != old_lift || inside != old_inside || skip_lift != old_skip_lift || dungeon != old_dungeon;
}
