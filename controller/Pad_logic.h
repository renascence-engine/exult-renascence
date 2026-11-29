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
#ifndef PAD_LOGIC_H
#define PAD_LOGIC_H
#include <vector>

/*
 *  The arithmetic of gamepad play, with no SDL and no game state (so a
 *  later version can run it on another core, and Controller_map_test.cc can
 *  test it): stick shaping, cursor steps, target order, snap choice, radial
 *  choice and trigger edges.
 */
namespace Pad_logic {
	// A stick reading in -1..1 with a round dead zone: inside it the result
	// is (0, 0); outside, the length runs 0..1 over the rest of the range
	// and the direction is kept.
	struct Stick {
		float x = 0;
		float y = 0;
	};

	Stick shape_stick(float x, float y, float dead_zone);
	// A raw SDL axis value (-32768..32767) as -1..1.
	float axis_to_float(int value);

	// Cursor movement for one frame: pixels in x and y for a shaped stick,
	// a top speed (pixels per second) and the frame time. The speed grows
	// with the square of the stick length so small pushes aim finely.
	struct Step {
		float dx = 0;
		float dy = 0;
	};

	Step cursor_step(Stick s, float pixels_per_second, unsigned frame_ms);

	// Adds a step to a position, carrying the fraction between frames, and
	// keeps the result inside 0..max_x-1, 0..max_y-1.
	struct Cursor {
		float x = 0;
		float y = 0;
	};

	Cursor move_cursor(Cursor c, Step s, int max_x, int max_y);

	// Combat targets.
	struct Target {
		long id   = 0;
		long dist = 0;    // Squared distance from the avatar, in tiles.
	};

	// Nearest first; equal distances by id, so the order never flickers.
	std::vector<long> order_targets(std::vector<Target> targets);
	// The target after current in an ordered list, wrapping around. If
	// current is not in the list the nearest one. -1 for an empty list.
	long next_target(const std::vector<long>& ordered, long current);

	// Cursor snap: pick the point best in the direction of the stick.
	struct Point {
		int x = 0;
		int y = 0;
	};

	// Returns the index of the nearest point inside a 50-degree cone around
	// (dirx, diry), or -1. Points closer than min_dist pixels to the cursor
	// (the one it is already on) are skipped.
	int pick_snap(Point from, float dirx, float diry, const std::vector<Point>& points, int min_dist = 3);
	// Radial menu: which of count entries a shaped stick points at. Entry 0
	// is straight up and they run clockwise. -1 if the stick is inside the
	// middle (shorter than min_length, 0..1).
	int pick_radial(Stick s, int count, float min_length = 0.5F);
	// A trigger as a button: pressed above on_level, released below
	// off_level (both 0..1). Returns the new state.
	bool trigger_state(bool was_down, float value, float on_level = 0.55F, float off_level = 0.35F);
}    // namespace Pad_logic
#endif
