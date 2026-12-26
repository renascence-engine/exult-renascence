/*
 *  relit_collect.h - Pure steps of the Relit light collection (relit_collect_core.cc)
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
#ifndef RELIT_COLLECT_H
#define RELIT_COLLECT_H

#include "relit/lightrender.h"

#include <SDL3/SDL_render.h>    // (For the vector of SDL_Vertex in lightrender.h.)

#include <cstddef>
#include <vector>
class Game_window;

// How many openings (doorways and windows letting the day in) the lighting is given; the nearest come first.
constexpr std::size_t relit_max_openings = 32;

// No more openings are taken once there are relit_max_openings.
bool Relit_openings_full(const std::vector<Opening>& openings);
// A window's opening, once: a piece of the same window (shutters beside it, a window in two pieces) already there takes
// the lesser let_in instead.  True if it was added.
bool Relit_add_window_opening(std::vector<Opening>& openings, const Opening& o);
// Nearest the Avatar's screen spot (ax, ay) first, those that cast shadows before those that don't; equal keys keep
// the order they were found in (changed from f2fdb21: a stable sort, so the order doesn't depend on the library).
void Relit_sort_lights(std::vector<Point_light>& lights, int ax, int ay);

// The roof over a tile for the rain and the shelter test.  `roof` is the lift the game's roof test found (255: none).
// Below skip_lift that is a surface that's shown (an upper floor, a wall's body), no roof, so the roof is what's hidden
// above: `hidden`, the lowest blocked lift at or above skip_lift (-1: none), else `next_roof`, the next roof above the one
// found (255: none).  With neither, or when `roof` is already at or above skip_lift, `roof` is kept.
// (From britannia-relit/britannia-relit issues #16 and #19, by vandrioni, v0.3.2, GPL-2.0-or-later.)
int Relit_roof_above_shown(int roof, int skip_lift, int hidden, int next_roof);
// The roof over a cave tile seen from an adjoining house (#19): the hidden roof, `hidden` being the lowest blocked lift
// at or above the skip lift (-1: none), and 255 (none) otherwise.  Outdoors, exposed rock is not sheltered: the caller
// asks only while the Avatar is inside and not in a cave.
int Relit_dungeon_roof(int hidden);
// Must the roof map be rebuilt, not just scrolled?  Yes when what it was built for has changed: the Avatar's lift, whether
// it is inside, the first lift hidden (skip_lift, which decides which roofs are shown) or whether it is in a cave.
// (changed from v0.3.2: the pure form of the test in update_lighting.)
bool Relit_roof_map_stale(
		int lift, bool inside, int skip_lift, bool dungeon, int old_lift, bool old_inside, int old_skip_lift, bool old_dungeon);
// How much of the ground in view is always snow and ice (Serpent Isle's north), 0-1.
float Frozen_ground(Game_window* gwin);
#endif
