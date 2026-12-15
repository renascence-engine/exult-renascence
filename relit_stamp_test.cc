/*
 *  relit_stamp_test.cc - Tests for the Relit G-buffer stamp geometry (gbuffer.h)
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

#include "relit/gbuffer.h"

#include <iostream>

static int failures = 0;
#define CHECK(cond)                                                                       \
	do {                                                                                  \
		if (!(cond)) {                                                                    \
			std::cerr << __FILE__ << ':' << __LINE__ << ": CHECK failed: " #cond << '\n'; \
			++failures;                                                                   \
		}                                                                                 \
	} while (0)

// One pixel of a stamp: surface and normal words.
static void stamp1(const Gbuf_stamp& s, int x, int y, uint32& g, uint32& n) {
	g = 0;
	n = 0;
	s.stamp(&g, &n, x, y, 1);
}

constexpr static uint32 normal(unsigned r, unsigned g) {
	return r | (g << 8);
}

int main() {
	// The box of a 2x2x2 object with its hot spot at (100, 100) on lift 0, and on lift 1 (4 units up, drawn 4 up-left).
	const Gbuf_stamp box = Gbuf_stamp::object_box(100, 100, 0, 2, 2, 2, 0);
	CHECK(box.mode == Gbuf_stamp::Box);
	CHECK(box.za == 0 && box.zb == 8 && box.xb == 101 && box.yb == 101 && box.xa == 85 && box.ya == 85);
	const Gbuf_stamp up = Gbuf_stamp::object_box(100, 100, 1, 2, 2, 2, Gbuf::Actor);
	CHECK(up.za == 4 && up.zb == 12 && up.xb == 105 && up.yb == 105 && up.xa == 89 && up.ya == 89);
	CHECK(up.flags == Gbuf::Actor);

	uint32 g;
	uint32 n;
	// The middle of the top: Z 8 where the ray leaves, 0 where it enters, facing straight up.
	stamp1(box, 90, 90, g, n);
	CHECK(g == Gbuf::pack(8, 0, Gbuf::Face_top, Gbuf::Solid));
	CHECK(n == Gbuf::up_normal);
	// Near the east edge of the top: 1 unit from the edge, bevel 2, so the east weight is (1 - 1/2)^2 = 0.25 and the
	// normal is (0.25, 0, 1) normalised: x 127 * 0.25 / 1.0308 = 30.8, so 128 + 31.
	stamp1(box, 92, 90, g, n);
	CHECK(g == Gbuf::pack(8, 0, Gbuf::Face_top, Gbuf::Solid));
	CHECK(n == normal(159, 128));
	// The east face: the ray leaves at Z = xb - x = 6, facing east.
	stamp1(box, 95, 90, g, n);
	CHECK(g == Gbuf::pack(6, 0, Gbuf::Face_east, Gbuf::Solid));
	CHECK(n == normal(255, 128));
	// The south face: Z = yb - y = 5, facing south.
	stamp1(box, 88, 96, g, n);
	CHECK(g == Gbuf::pack(5, 0, Gbuf::Face_south, Gbuf::Solid));
	CHECK(n == normal(128, 255));
	// Joined east (a floor laid in pieces): no east face, the top runs on.
	Gbuf_stamp floor  = box;
	floor.joined_east = true;
	stamp1(floor, 95, 90, g, n);
	CHECK(g == Gbuf::pack(8, 0, Gbuf::Face_top, Gbuf::Solid));
	// A roof (snap_top 9): the side pixels count as its level top.
	Gbuf_stamp roof = box;
	roof.snap_top   = roof.zb - roof.za + 1;
	roof.material   = Gbuf::Roof;
	stamp1(roof, 95, 90, g, n);
	CHECK(g == Gbuf::pack(8, 0, Gbuf::Face_top, Gbuf::Roof));
	CHECK(n == Gbuf::up_normal);
	// Glow goes in the normal's blue and alpha bytes, only up and left of glow_min_e.
	Gbuf_stamp lamp = box;
	lamp.glow       = 32;
	lamp.glow_kind  = 1;
	stamp1(lamp, 90, 90, g, n);
	CHECK(n == (Gbuf::up_normal | (32u << 16) | (1u << 24)));
	lamp.glow_min_e = 30;    // (xb - x) + (yb - y) = 22 there: too near the corner.
	stamp1(lamp, 90, 90, g, n);
	CHECK(n == Gbuf::up_normal);
	// Raised by 4 (standing on higher land): everything moves along the line of sight.
	Gbuf_stamp raised = box;
	raised.raise(4);
	CHECK(raised.za == 4 && raised.zb == 12 && raised.xa == 89 && raised.xb == 105 && raised.ya == 89 && raised.yb == 105);
	// A constant stamp fills every pixel with its words.
	const Gbuf_stamp flat = Gbuf_stamp::constant(Gbuf::ground_pixel);
	uint32           gs[3];
	uint32           ns[3];
	flat.stamp(gs, ns, 0, 0, 3);
	CHECK(gs[0] == Gbuf::ground_pixel && gs[2] == Gbuf::ground_pixel && ns[1] == Gbuf::up_normal);
	// Packing clamps to a byte; a zero normal packs as straight up.
	CHECK(Gbuf::pack(300, -5, 1, 2) == (255u | (0u << 8) | (1u << 16) | (2u << 24)));
	CHECK(Gbuf::pack_normal(0, 0, 0) == Gbuf::up_normal);
	CHECK(Gbuf::pack_normal(-1, 0, 0) == normal(1, 128));
	// A window pane: only the glow bytes of what's behind change.
	Gbuf_stamp pane = box;
	pane.pane_glow  = 22;
	uint32 behind   = 0x0000abcdu;
	pane.stamp_pane(&behind, 1);
	CHECK(behind == (0xabcdu | (22u << 16) | (1u << 24)));
	if (failures != 0) {
		std::cerr << failures << " failure(s)\n";
		return 1;
	}
	std::cout << "relit_stamp_test: ok\n";
	return 0;
}
