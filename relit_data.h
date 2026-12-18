/*
 *  relit_data.h - Per-game numbers of the Relit port, read from hd_lights.txt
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
#ifndef RELIT_DATA_H
#define RELIT_DATA_H

#include <array>
#include <iosfwd>
#include <string>
#include <vector>

/*
 *  The numbers Britannia Relit (f2fdb21) keeps in its C++ and that belong to one game: the calendar, the sun and moon
 *  colours and heights, the palette ids, the colour rules for shore sand and grass, and the flats of solid rock. They
 *  are read from rows of hd_lights.txt (<PATCH> or the bundled file), in the section of the current game. A row that is
 *  missing leaves the value neutral (no shape, no palette id, no replaced palette), so a game with no rows has no
 *  ships, rock, stars or street lights. A row that can't be read is logged and skipped. No SDL and no game state.
 *
 *  Rows are words, then key=value pairs (values comma-separated):
 *    calendar  season_days=10 year_days=40 start_day=17 day_length=13.5,4.25 sun_peak=47,17 summer_phase=0.375
 *    moons     lunar_days=28 lunar_start=4 trammel=9,8,1 felucca=0,1,1,2,2,3,3,4,5,5,6,6,7,7
 *    sky       day=r,g,b night=r,g,b bounce_day=r,g,b bounce_night=r,g,b sun_noon=r,g,b sun_sunset=r,g,b sun_gain=2.6
 *              moon_peak=60,46 moon_gain=0.24,0.12 moon_colour0=r,g,b moon_colour1=r,g,b still_moon=r,g,b
 *    palettes  day=0 lightning=10 replace=0,1,2,4,5,6,7,10,11,12
 *    shore     sandy=20,15,40 grassy=12,12
 *    rock_flats <shape> ...        (solid rock, drawn black)
 *    star_flat  <shape> <frames>   (night sky: frames below <frames> show stars)
 *    ships      <shape> ...        (the shapes whose barges are ships, which float)
 *    street_lights <shape> ...     (lights that don't mean someone's home: their windows don't glow)
 *    weather_region x y r wet storm fog cold gloom dry mild   (a region's weather: a middle and size in tiles, then the
 *                                   Britannia Relit Region fields; rows add up, one per region)
 *    climate    history_hours=360     (how many game hours of weather the ground remembers)
 *    unlit      <shape> ...        (shapes this engine's shape_info.txt makes lights that Relit treats as giving none,
 *                                   for its lighting and the palette, as Britannia Relit's data does)
 */
class Relit_data {
public:
	struct Rgb {
		float r = 0;
		float g = 0;
		float b = 0;
	};

	struct Calendar {
		int   season_days  = 10;
		int   year_days    = 40;
		int   start_day    = 17;    // Day 0 is Summer 8.
		float day_mid      = 13.5f;
		float day_amp      = 4.25f;
		float peak_mid     = 47;
		float peak_amp     = 17;
		float summer_phase = 0.375f;
	};

	struct Moons {
		int                 lunar_days  = 28;
		int                 lunar_start = 4;
		int                 trammel[3]  = {9, 8, 1};    // phase = max(0, (dom + [1]) % [0] - [2]).
		std::array<int, 14> felucca     = {0, 1, 1, 2, 2, 3, 3, 4, 5, 5, 6, 6, 7, 7};
	};

	struct Sky {
		Rgb   day            = {0.20f, 0.235f, 0.31f};
		Rgb   night          = {0.070f, 0.085f, 0.16f};
		Rgb   bounce_day     = {0.10f, 0.085f, 0.06f};
		Rgb   bounce_night   = {0.015f, 0.015f, 0.03f};
		Rgb   sun_noon       = {1.00f, 0.95f, 0.86f};
		Rgb   sun_sunset     = {1.00f, 0.48f, 0.20f};
		float sun_gain       = 2.6f;
		float moon_peak[2]   = {60.0f, 46.0f};
		float moon_gain[2]   = {0.24f, 0.12f};
		Rgb   moon_colour[2] = {
                {0.55f, 0.68f,  1.0f},
                { 1.0f, 0.82f, 0.60f}
        };
		Rgb still_moon = {0.13f, 0.17f, 0.30f};
	};

	struct Palettes {
		int              day       = -1;    // -1: no row (Relit mode has no day palette; update_lighting does nothing).
		int              lightning = -1;
		std::vector<int> replace;
	};

	struct Shore {
		// A palette entry is sand if r >= g + sandy[0], g >= b + sandy[1] and r >= sandy[2]; grass if g >= r + grassy[0]
		// and g >= b + grassy[1].
		int sandy[3]  = {20, 15, 40};
		int grassy[2] = {12, 12};
	};

	// One region of Climate::sample (Britannia Relit climate.cc Region): where the weather's more or less of something.
	struct Weather_region {
		float x = 0, y = 0, r = 1;    // Middle and size, tiles.
		float wet   = 0;              // More cloud and rain.
		float storm = 0;              // More thunder.
		float fog   = 0;              // More fog.
		float cold  = 0;              // Degrees colder (mountains).
		float gloom = 0;              // Never less cloud than this.
		float dry   = 0;              // 1: no rain or snow at all (desert), and warmer.
		float mild  = 0;              // Degrees warmer in winter (islands, by the sea).
	};

	struct Climate_rules {
		int history_hours = 15 * 24;    // Long enough for a winter's snow to have built up.
	};

	Calendar calendar;
	Moons    moons;
	Sky      sky;
	Palettes palettes;
	Shore    shore;
	// (No game's shape numbers here: they come from a game's rows in hd_lights.txt.)
	std::vector<int>            rock_flats;
	int                         star_shape  = -1;
	int                         star_frames = 0;
	std::vector<int>            ship_shapes;
	std::vector<int>            street_lights;
	std::vector<int>            unlit;      // (None unless a row lists them.)
	std::vector<Weather_region> regions;    // (None: no regional weather.)
	Climate_rules               climate;

	// The rows of 'section' ("[bg]" or "[si]") from the text of an hd_lights.txt. Problems go to 'log', one line each,
	// named 'name'. Rows other than the ones above are not this file's business and are ignored without a message.
	void load(std::istream& in, const std::string& section, std::ostream& log, const std::string& name = "hd_lights.txt");
	// Is 'cmd' a row type of this class? (The light loader skips them.)
	static bool is_row(const std::string& cmd);
	// Does the text of an hd_lights.txt have a game's section ([bg] or [si])? A file without one is not an
	// hd_lights.txt (corrupt, or another file), and Relit mode falls back (gamewin.cc).
	static bool has_section(std::istream& in);
	// The data folder's hd_lights.txt is missing (the neutral defaults are used) or has a section; else false,
	// with why in 'why'.
	static bool file_usable(std::string& why);
	bool        is_rock(int shape) const;
	bool        is_street_light(int shape) const;
	bool        is_unlit(int shape) const;
	bool        replaces_palette(int id) const;
	// The current game's, read once from hd_lights.txt (relit_frame.cc).
	static const Relit_data& get();
	static void              reload();
};

#endif
