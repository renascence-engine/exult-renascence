/*
 *  relit_data_test.cc - Tests for the Relit per-game numbers.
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

#include "relit_data.h"

#include <cmath>
#include <iostream>
#include <sstream>
#include <string>

static int failures = 0;
#define CHECK(cond)                                                                       \
	do {                                                                                  \
		if (!(cond)) {                                                                    \
			std::cerr << __FILE__ << ':' << __LINE__ << ": CHECK failed: " #cond << '\n'; \
			++failures;                                                                   \
		}                                                                                 \
	} while (0)

static Relit_data parse(const std::string& text, const std::string& section, std::string& log) {
	std::istringstream in(text);
	std::ostringstream out;
	Relit_data         d;
	d.load(in, section, out, "t.txt");
	log = out.str();
	return d;
}

int main() {
	std::string      log;
	const Relit_data stock;
	// No rows (or another game's section): no game's shapes or palette ids.
	{
		const Relit_data d = parse("# nothing\n[bg]\nlight 1 0 1 #ffffff 0 0\n", "[bg]", log);
		CHECK(log.empty());
		CHECK(d.rock_flats.empty() && d.ship_shapes.empty() && d.street_lights.empty() && d.star_shape < 0);
		CHECK(d.palettes.day < 0 && d.palettes.lightning < 0 && d.palettes.replace.empty());
		const Relit_data si = parse(
				"[bg]\nrock_flats 48 12\nships 791\npalettes day=0 lightning=10 replace=1\n[si]\nsky sun_gain=2\n", "[si]", log);
		CHECK(si.rock_flats.empty() && si.ship_shapes.empty() && si.street_lights.empty() && si.star_shape < 0);
		CHECK(si.palettes.day < 0 && si.palettes.replace.empty() && !si.is_rock(48));
		CHECK(d.calendar.year_days == 40 && d.calendar.start_day == 17);
		CHECK(d.calendar.day_mid == 13.5f && d.calendar.day_amp == 4.25f);
		CHECK(d.calendar.peak_mid == 47 && d.calendar.peak_amp == 17);
		CHECK(d.sky.sun_gain == 2.6f && d.sky.moon_peak[0] == 60 && d.sky.moon_peak[1] == 46);
		CHECK(d.shore.sandy[0] == 20 && d.shore.grassy[1] == 12);
	}
	// The bundled [bg] rows equal the defaults (checked here against the same text the data file carries).
	{
		const std::string text
				= "[bg]\n"
				  "calendar  season_days=10 year_days=40 start_day=17 day_length=13.5,4.25 sun_peak=47,17 summer_phase=0.375\n"
				  "moons     lunar_days=28 lunar_start=4 trammel=9,8,1 felucca=0,1,1,2,2,3,3,4,5,5,6,6,7,7\n"
				  "sky       day=0.20,0.235,0.31 sun_gain=2.6 moon_peak=60,46 moon_gain=0.24,0.12\n"
				  "sky       moon_colour0=0.55,0.68,1.0 moon_colour1=1.0,0.82,0.60 still_moon=0.13,0.17,0.30\n"
				  "palettes  day=0 lightning=10 replace=0,1,2,4,5,6,7,10,11,12\n"
				  "shore     sandy=20,15,40 grassy=12,12\n"
				  "rock_flats 48 12\n"
				  "star_flat  48 4\n";
		const Relit_data d = parse(text, "[bg]", log);
		CHECK(log.empty());
		CHECK(d.sky.day.r == stock.sky.day.r && d.sky.day.g == stock.sky.day.g && d.sky.day.b == stock.sky.day.b);
		CHECK(d.sky.moon_colour[1].g == stock.sky.moon_colour[1].g);
		CHECK(d.sky.still_moon.b == stock.sky.still_moon.b);
		CHECK(d.moons.felucca == stock.moons.felucca);
		CHECK(d.palettes.day == 0 && d.palettes.lightning == 10 && d.replaces_palette(12) && !d.replaces_palette(3));
		CHECK(d.is_rock(48) && d.is_rock(12) && !d.is_rock(1));
		CHECK(d.star_shape == 48 && d.star_frames == 4);
	}
	// 'unlit': none by default; a row lists them.
	{
		CHECK(!stock.is_unlit(889));
		const Relit_data d = parse("[bg]\nunlit 889 12\n", "[bg]", log);
		CHECK(log.empty());
		CHECK(d.is_unlit(889) && d.is_unlit(12) && !d.is_unlit(526));
	}
	// Another game's rows are not read; the section matters.
	{
		const Relit_data d = parse("[bg]\nsky sun_gain=3\n[si]\nsky sun_gain=1.5\npalettes lightning=9\n", "[si]", log);
		CHECK(log.empty());
		CHECK(d.sky.sun_gain == 1.5f && d.palettes.lightning == 9);
		const Relit_data b = parse("[bg]\nsky sun_gain=3\n[si]\nsky sun_gain=1.5\n", "[bg]", log);
		CHECK(b.sky.sun_gain == 3.0f);
	}
	// A bad row is logged with its line and skipped whole; the good ones still apply.
	{
		const Relit_data d = parse(
				"[bg]\nsky sun_gain=4 moon_peak=60\nsky sun_gain=abc\ncalendar year_days=0\npalettes replace=\nstar_flat 48\n"
				"shore sandy=1,2\nmoons trammel=0,8,1\nrock_flats 5 x\nsky bogus=1\ncalendar day_length=14,3\n",
				"[bg]", log);
		CHECK(d.sky.sun_gain == stock.sky.sun_gain);
		CHECK(d.calendar.year_days == 40 && d.calendar.day_mid == 14.0f && d.calendar.day_amp == 3.0f);
		CHECK(d.palettes.replace.empty());
		CHECK(d.star_frames == 0 && d.shore.sandy[0] == 20 && d.moons.trammel[0] == 9);
		CHECK(!d.is_rock(48));
		int lines = 0;
		for (const char c : log) {
			lines += c == '\n';
		}
		CHECK(lines == 9);
		CHECK(log.find("t.txt:3: can't understand") != std::string::npos);
		CHECK(log.find("t.txt:2:") != std::string::npos);
	}
	// A file with a game's section is an hd_lights.txt; garbage or another file is not (Relit mode falls back).
	{
		std::istringstream good("# lights\n  [BG]  # Black Gate\nlight 1 0 1 #ffffff 0 0\n");
		std::istringstream bad("\x89PNG\r\n\x1a\n garbage [bg is not a section\n");
		std::istringstream empty("");
		CHECK(Relit_data::has_section(good));
		CHECK(!Relit_data::has_section(bad));
		CHECK(!Relit_data::has_section(empty));
	}
	// Weather regions and the climate row: ten numbers a region; rows add up; a bad row is skipped whole.
	{
		const Relit_data d
				= parse("[bg]\nclimate history_hours=100\nweather_region 540 335 200 0.05 0.25 0.06 0 0 0 0  # Yew\n"
						"weather_region 1 2 3 0.1 0.2 0.3 4 5 6 7\n[si]\nweather_region 9 9 9 0 0 0 0 0 0 0\n",
						"[bg]", log);
		CHECK(log.empty());
		CHECK(d.climate.history_hours == 100 && d.regions.size() == 2);
		CHECK(d.regions[0].x == 540 && d.regions[0].r == 200 && d.regions[0].storm == 0.25f && d.regions[0].fog == 0.06f);
		CHECK(d.regions[1].cold == 4 && d.regions[1].gloom == 5 && d.regions[1].dry == 6 && d.regions[1].mild == 7);
		const Relit_data bad
				= parse("[bg]\nweather_region 1 2 3\nweather_region 1 2 0 0 0 0 0 0 0 0\nweather_region 1 2 3 0 0 0 0 0 0 0 0\n"
						"weather_region 1 2 3 0 0 x 0 0 0 0\nclimate history_hours=1.5\nclimate bogus=1\n",
						"[bg]", log);
		CHECK(bad.regions.empty() && bad.climate.history_hours == 360);
		int lines = 0;
		for (const char c : log) {
			lines += c == '\n';
		}
		CHECK(lines == 6);
		const Relit_data none = parse("[bg]\nsky sun_gain=2\n", "[bg]", log);
		CHECK(none.regions.empty() && Relit_data::is_row("weather_region") && Relit_data::is_row("climate"));
	}
	// Row words that are the light loader's are not this class's.
	CHECK(Relit_data::is_row("sky") && Relit_data::is_row("rock_flats") && !Relit_data::is_row("light"));
	if (failures != 0) {
		std::cerr << failures << " failure(s)\n";
		return 1;
	}
	std::cout << "relit_data_test: ok\n";
	return 0;
}
