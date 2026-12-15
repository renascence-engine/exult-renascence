/*
 *  relit_climate.h - The calendar and the moons for the Relit lighting
 *
 *  Copyright (C) 2026  Britannia Relit (adopted from f2fdb21 climate.h, GPL-2.0-or-later)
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
#ifndef RELIT_CLIMATE_H
#define RELIT_CLIMATE_H

/*
 *  The parts of Britannia Relit's climate (f2fdb21 climate.h) the phase 1 lighting reads: the sun's day length and
 *  noon height through the year, and the two moons' phases.  The numbers (a year of four ten-day seasons, the sun's
 *  swing, Trammel's and Felucca's months) are the game's, from hd_lights.txt (relit_data.h); the defaults are Black
 *  Gate's.  The weather (Climate::sample, the ground's snow and wet) is not in phase 1: the sky is clear, 10 degrees.
 */
class Climate {
public:
	struct Sky {
		float cloud = 0;     // 0 clear to 1 overcast.
		float rain  = 0;     // Falling, 0-1.
		float snow  = 0;     // Falling, 0-1.
		float fog   = 0;     // 0-1.
		float storm = 0;     // A thunderstorm, 0-1.
		float gale  = 0;     // The wind: 0 a breeze, 1 a gale.
		float temp  = 10;    // Degrees.
	};

	struct Ground {
		float wet  = 0;
		float snow = 0;
		float ice  = 0;
	};

	// The sun on a day (game minutes): hours from sunrise to sunset (round 13:00), short in winter and long in
	// summer, and its height at noon.
	static void sun_for(double minutes, float& day_length, float& peak);
	// 1 to the month's length.
	static int lunar_day(int day);
	// 0 (new) to 7; 4 is full.
	static int moon_phase(int moon, int dom);
	// How far through its cycle each moon is (game minutes), 0-1 (0 new, 0.5 full), moving on smoothly.
	// 'held_dom' (1-28, testing) keeps the moons as on that day of their month.
	static void     moons_for(double minutes, float phase[2], int held_dom = -1);
	static Climate& get();
	// Is it deciding the seasons?  (Black Gate, the Relit lighting's weather, and seasons on in its options.)
	static bool active();

	// Once a frame: the weather where the Avatar is (phase 1: none).
	void update(int tx, int ty, double minutes) {
		(void)tx;
		(void)ty;
		(void)minutes;
	}

	const Sky& now() const {
		return sky;
	}

	const Ground& ground() const {
		return grd;
	}

private:
	Sky    sky;
	Ground grd;
};

#endif
