/*
 *  text_effect_ticks_test.cc - Unit test for the floating text duration maths.
 *
 *  This program is free software; you can redistribute it and/or modify
 *  it under the terms of the GNU General Public License as published by
 *  the Free Software Foundation; either version 2 of the License, or
 *  (at your option) any later version.
 */
#ifdef HAVE_CONFIG_H
#	include <config.h>
#endif
#include "text_effect_ticks.h"

#include <cstdio>
using namespace Text_effect_ticks;
static int failures = 0;
#define CHECK(cond)                                                     \
	do {                                                                \
		if (!(cond)) {                                                  \
			std::printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond); \
			++failures;                                                 \
		}                                                               \
	} while (0)

int main() {
	// Stock: the default 100% is 10 ticks for every length (effects.cc used a fixed 10).
	for (int n = 0; n <= 500; ++n) {
		CHECK(Ticks(n, 100) == 10);
		CHECK(Ticks(n, 0) == 10);    // Below 100 clamps to stock.
		CHECK(Ticks(n, -50) == 10);
	}
	// Short text is never shorter than stock, whatever the percentage.
	CHECK(Ticks(5, 150) == 15);
	CHECK(Ticks(20, 200) == 20);
	// Longer text stays longer, one tick per 4 characters beyond 20.
	CHECK(Ticks(21, 150) == 16);     // base 11
	CHECK(Ticks(60, 150) == 30);     // base 20
	CHECK(Ticks(100, 200) == 60);    // base 30
	// Monotonic in length and in percentage; capped.
	for (int p = 100; p <= 400; p += 50) {
		int prev = 0;
		for (int n = 0; n <= 400; ++n) {
			const int t = Ticks(n, p);
			CHECK(t >= prev);
			CHECK(t >= 10 && t <= max_ticks);
			prev = t;
		}
	}
	CHECK(Ticks(1000, 400) == 120);
	CHECK(Ticks(1000, 5000) == 120);    // Percent clamps to 400.
	CHECK(Ticks(70, 100) == 10);
	if (failures == 0) {
		std::printf("text_effect_ticks_test: ok\n");
	}
	return failures ? 1 : 0;
}
