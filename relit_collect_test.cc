/*
 *  relit_collect_test.cc - Tests for the pure steps of the Relit light collection
 *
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

#include <iostream>

static int failures = 0;
#define CHECK(cond)                                                                       \
	do {                                                                                  \
		if (!(cond)) {                                                                    \
			std::cerr << __FILE__ << ':' << __LINE__ << ": CHECK failed: " #cond << '\n'; \
			++failures;                                                                   \
		}                                                                                 \
	} while (0)

static Opening window_at(float x, float y, float let_in) {
	Opening o{};
	o.x          = x;
	o.y          = y;
	o.z          = 0;
	o.in_x       = 0;
	o.in_y       = 1;
	o.half_width = 8;
	o.height     = 12;
	o.window     = true;
	o.let_in     = let_in;
	return o;
}

static Point_light light_at(float x, float y, float z, bool shadow, float r) {
	Point_light l{};
	l.x      = x;
	l.y      = y;
	l.z      = z;
	l.r      = r;
	l.shadow = shadow;
	return l;
}

int main() {
	// The opening scan stops at 32: 31 is not full, 32 is.
	{
		std::vector<Opening> openings;
		for (int i = 0; i < 31; i++) {
			CHECK(Relit_add_window_opening(openings, window_at(100.0f * float(i), 0, 1)));
		}
		CHECK(!Relit_openings_full(openings));
		CHECK(Relit_add_window_opening(openings, window_at(5000, 0, 1)));
		CHECK(openings.size() == relit_max_openings);
		CHECK(Relit_openings_full(openings));
	}
	// Two pieces of one window (within 10 units, same way in) are one opening, shut if either is.
	{
		std::vector<Opening> openings;
		CHECK(Relit_add_window_opening(openings, window_at(50, 50, 1.0f)));
		CHECK(!Relit_add_window_opening(openings, window_at(56, 52, 0.3f)));
		CHECK(openings.size() == 1 && openings[0].let_in == 0.3f);
		// Facing the other way in: another opening.
		Opening other = window_at(50, 50, 1.0f);
		other.in_y    = -1;
		CHECK(Relit_add_window_opening(openings, other));
		CHECK(openings.size() == 2);
	}
	// Lights: those with shadows first, nearest first; equal keys keep the order they were found in.
	{
		std::vector<Point_light> lights;
		lights.push_back(light_at(30, 0, 0, false, 1));    // No shadow: last.
		lights.push_back(light_at(20, 0, 0, true, 2));     // Distance 20 from (0, 0).
		lights.push_back(light_at(0, 20, 0, true, 3));     // Also 20: after the one before it.
		lights.push_back(light_at(10, 0, 0, true, 4));     // Nearest.
		lights.push_back(light_at(0, -20, 0, true, 5));    // Also 20.
		lights.push_back(light_at(5, 5, 5, true, 6));      // On the screen at (0, 0): distance 0.
		Relit_sort_lights(lights, 0, 0);
		CHECK(lights.size() == 6);
#ifndef RELIT_CAPTURE_SHIM
		const float order[6] = {6, 4, 2, 3, 5, 1};
		for (int i = 0; i < 6; i++) {
			CHECK(lights[size_t(i)].r == order[i]);
		}
#endif
		CHECK(!lights.back().shadow);
		// The same lights in the same order always come out the same.
		std::vector<Point_light> again = {light_at(20, 0, 0, true, 2), light_at(0, 20, 0, true, 3)};
		Relit_sort_lights(again, 0, 0);
		CHECK(again[0].r == 2 && again[1].r == 3);
	}
	{    // The roof over a shown upper floor or wall top is the hidden roof above it (Britannia Relit #16, #19, vandrioni).
		CHECK(Relit_roof_above_shown(4, 8, 8, 255) == 8);       // A wall's body: the hidden roof at the skip lift.
		CHECK(Relit_roof_above_shown(4, 8, 12, 255) == 12);     // Hidden roof higher up.
		CHECK(Relit_roof_above_shown(4, 8, -1, 12) == 12);      // None hidden: the next roof above the one found.
		CHECK(Relit_roof_above_shown(4, 8, -1, 255) == 4);      // Nothing above: unchanged.
		CHECK(Relit_roof_above_shown(8, 8, 12, 12) == 8);       // Already a hidden roof: unchanged.
		CHECK(Relit_roof_above_shown(255, 8, 8, 12) == 255);    // Open sky: unchanged.
		// The Avatar's own floor upstairs (r1, lift > 0): the hidden roof covers the wall tops, but no 'next roof' is taken.
		CHECK(Relit_roof_above_shown(4, 8, 8, 255) == 8);     // (As r0 with no next roof given.)
		CHECK(Relit_roof_above_shown(4, 8, -1, 255) == 4);    // Not sheltered by a roof it can't see: kept.
		// A cave tile seen from an adjoining house (#19): the hidden roof, else none.
		CHECK(Relit_dungeon_roof(8) == 8);
		CHECK(Relit_dungeon_roof(0) == 0);    // (A blocked lift 0 is a roof at 0.)
		CHECK(Relit_dungeon_roof(-1) == 255);
		// The roof map is rebuilt when the first hidden lift changes (#16: a different floor shown), or a cave is entered.
		CHECK(!Relit_roof_map_stale(0, true, 8, false, 0, true, 8, false));
		CHECK(Relit_roof_map_stale(0, true, 12, false, 0, true, 8, false));    // skip_lift only.
		CHECK(Relit_roof_map_stale(0, true, 8, true, 0, true, 8, false));      // Cave only.
		CHECK(Relit_roof_map_stale(1, true, 8, false, 0, true, 8, false));     // Lift only.
		CHECK(Relit_roof_map_stale(0, false, 8, false, 0, true, 8, false));    // Inside only.
	}
	if (failures != 0) {
		std::cerr << failures << " failure(s)\n";
		return 1;
	}
	std::cout << "relit_collect_test: ok\n";
	return 0;
}
