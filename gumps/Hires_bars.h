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
#ifndef HIRES_BARS_H
#define HIRES_BARS_H
#include <cstdint>
#include <vector>

/*
 *  Stat bars at native resolution as a pure function: values, the bar's
 *  game-pixel size and the layer scale in; rectangles and colours out.
 *  No SDL, no game state (engineering-policy rule 12).
 */
namespace Hires {
	struct Px_rect {
		int x = 0;
		int y = 0;
		int w = 0;
		int h = 0;
	};

	// Straight (non-premultiplied) colour.
	struct Rgba {
		uint8_t r = 0;
		uint8_t g = 0;
		uint8_t b = 0;
		uint8_t a = 255;
	};

	// A bar's frame: the 1 px native edge, and the fill inside it.
	struct Bar_layout {
		Px_rect outer;       // The whole bar, edge included.
		Px_rect fill;        // The filled part (empty when value is 0).
		int     edge = 1;    // Native pixels.
	};

	// value/max clamped to 0..max; max <= 0 is an empty bar. (x, y) is the bar's top-left in
	// game pixels, (gw, gh) its size in game pixels; ratio is layer pixels per game pixel.
	// The fill width is the same fraction of the inner width as value is of max, rounded
	// to the nearest native pixel, and never reaches the full width unless value >= max.
	Bar_layout layout_bar(int value, int max, int x, int y, int gw, int gh, float ratio);
	// t in 0..1 between two colours.
	Rgba mix(Rgba a, Rgba b, float t);
	// The two ends of a bar's gradient from its base colour: lighter on top, darker below.
	Rgba bar_top(Rgba base);
	Rgba bar_bottom(Rgba base);
	// The colour of fill row `row` of `rows` (rows >= 1), quantised to at most `steps` distinct colours.
	Rgba bar_row(Rgba base, int row, int rows, int steps);
	// The number of gradient steps the fill needs for a given row count.
	int bar_steps(int rows, int max_steps);
}    // namespace Hires
#endif
