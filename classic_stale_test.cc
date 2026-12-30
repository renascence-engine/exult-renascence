/*
 *  classic_stale_test.cc - Tests for the classic-blit skip logic (imagewin/classic_stale.h)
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
#include "classic_stale.h"

#include <iostream>
static int failures = 0;
#define CHECK(cond)                                                                       \
	do {                                                                                  \
		if (!(cond)) {                                                                    \
			std::cerr << __FILE__ << ':' << __LINE__ << ": CHECK failed: " #cond << '\n'; \
			++failures;                                                                   \
		}                                                                                 \
	} while (0)

int main() {
	// Lighting off: the classic blit runs every frame and nothing goes stale.
	Classic_stale off;
	for (int i = 0; i < 3; ++i) {
		CHECK(!off.skip_classic(false));
		off.classic_done();
		off.lit_result(false, false);
	}
	CHECK(!off.stale);
	// Lit frames skip the classic blit and mark it stale.
	Classic_stale s;
	CHECK(s.skip_classic(true));
	s.classic_skipped();
	s.lit_result(true, true);
	CHECK(s.stale);
	CHECK(s.skip_classic(true));
	// Lighting goes off: classic runs, and clears the stale flag.
	CHECK(!s.skip_classic(false));
	s.classic_done();
	CHECK(!s.stale);
	// A skipped frame whose lit draw failed makes the next frame run the classic blit.
	Classic_stale f;
	f.classic_skipped();
	f.lit_result(true, false);
	CHECK(f.lit_failed);
	CHECK(!f.skip_classic(true));
	CHECK(f.stale);
	f.classic_done();
	f.lit_result(false, true);
	CHECK(!f.stale && !f.lit_failed);
	CHECK(f.skip_classic(true));
	if (failures) {
		std::cerr << failures << " failure(s)\n";
		return 1;
	}
	std::cout << "classic_stale_test: ok\n";
	return 0;
}
