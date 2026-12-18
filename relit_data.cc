/*
 *  relit_data.cc - Per-game numbers of the Relit port, read from hd_lights.txt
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

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdlib>
#include <istream>
#include <ostream>
#include <sstream>

namespace {
	std::string strip_comment(const std::string& s) {
		return s.substr(0, s.find('#'));
	}

	std::string lower(std::string s) {
		std::transform(s.begin(), s.end(), s.begin(), [](unsigned char c) {
			return char(std::tolower(c));
		});
		return s;
	}

	// "a,b,c" as numbers. False if there are not exactly 'count' (or at least 'count' if 'open'), or any is not a number.
	bool numbers(const std::string& text, std::vector<double>& out, size_t count, bool open = false) {
		out.clear();
		std::stringstream ss(text);
		std::string       item;
		while (std::getline(ss, item, ',')) {
			char*        end = nullptr;
			const double v   = std::strtod(item.c_str(), &end);
			if (item.empty() || *end != '\0') {
				return false;
			}
			out.push_back(v);
		}
		return open ? out.size() >= count : out.size() == count;
	}

	bool rgb(const std::string& text, Relit_data::Rgb& c) {
		std::vector<double> v;
		if (!numbers(text, v, 3)) {
			return false;
		}
		c = {float(v[0]), float(v[1]), float(v[2])};
		return true;
	}

	bool whole(double v) {
		return v == double(long(v));
	}
}    // namespace

bool Relit_data::is_row(const std::string& cmd) {
	return cmd == "calendar" || cmd == "moons" || cmd == "sky" || cmd == "palettes" || cmd == "shore" || cmd == "rock_flats"
		   || cmd == "star_flat" || cmd == "ships" || cmd == "street_lights" || cmd == "unlit" || cmd == "weather_region"
		   || cmd == "climate";
}

bool Relit_data::is_rock(int shape) const {
	return std::find(rock_flats.begin(), rock_flats.end(), shape) != rock_flats.end();
}

bool Relit_data::is_street_light(int shape) const {
	return std::find(street_lights.begin(), street_lights.end(), shape) != street_lights.end();
}

bool Relit_data::is_unlit(int shape) const {
	return std::find(unlit.begin(), unlit.end(), shape) != unlit.end();
}

bool Relit_data::replaces_palette(int id) const {
	return std::find(palettes.replace.begin(), palettes.replace.end(), id) != palettes.replace.end();
}

bool Relit_data::has_section(std::istream& in) {
	std::string line;
	while (std::getline(in, line)) {
		std::istringstream ls(strip_comment(line));
		std::string        cmd;
		if (ls >> cmd) {
			cmd = lower(cmd);
			if (cmd == "[bg]" || cmd == "[si]") {
				return true;
			}
		}
	}
	return false;
}

void Relit_data::load(std::istream& in, const std::string& section, std::ostream& log, const std::string& name) {
	*this            = Relit_data();
	bool        ours = false;
	std::string line;
	for (int lineno = 1; std::getline(in, line); lineno++) {
		std::istringstream ls(strip_comment(line));
		std::string        cmd;
		if (!(ls >> cmd)) {
			continue;
		}
		if (cmd.front() == '[') {
			ours = lower(cmd) == section;
			continue;
		}
		if (!ours || !is_row(cmd)) {
			continue;
		}
		// Each row is worked out on a copy, so a bad pair leaves the whole row unread.
		Relit_data          next = *this;
		bool                ok   = true;
		std::vector<double> v;
		std::string         word;
		if (cmd == "rock_flats" || cmd == "ships" || cmd == "street_lights" || cmd == "unlit") {
			std::vector<int>& list = cmd == "ships"           ? next.ship_shapes
									 : cmd == "street_lights" ? next.street_lights
									 : cmd == "unlit"         ? next.unlit
															  : next.rock_flats;
			list.clear();
			while (ok && (ls >> word)) {
				char*      end = nullptr;
				const long n   = std::strtol(word.c_str(), &end, 10);
				ok             = *end == '\0' && n >= 0;
				list.push_back(int(n));
			}
			ok = ok && !list.empty();
		} else if (cmd == "weather_region") {
			// x y r wet storm fog cold gloom dry mild: ten numbers, the size above 0.
			Weather_region w;
			float*         field[10] = {&w.x, &w.y, &w.r, &w.wet, &w.storm, &w.fog, &w.cold, &w.gloom, &w.dry, &w.mild};
			for (int i = 0; ok && i < 10; i++) {
				char* end = nullptr;
				ok        = bool(ls >> word);
				if (ok) {
					const double n = std::strtod(word.c_str(), &end);
					ok             = *end == '\0' && std::isfinite(n);
					*field[i]      = float(n);
				}
			}
			ok = ok && !(ls >> word) && w.r > 0;
			if (ok) {
				next.regions.push_back(w);
			}
		} else if (cmd == "star_flat") {
			long shape       = -1;
			long count       = -1;
			ok               = bool(ls >> shape >> count) && shape >= 0 && count >= 0 && !(ls >> word);
			next.star_shape  = int(shape);
			next.star_frames = int(count);
		} else {
			bool any = false;
			while (ok && (ls >> word)) {
				any                     = true;
				const size_t      eq    = word.find('=');
				const std::string key   = word.substr(0, eq);
				const std::string value = eq == std::string::npos ? "" : word.substr(eq + 1);
				if (eq == std::string::npos) {
					ok = false;
				} else if (cmd == "calendar") {
					if (key == "season_days" || key == "year_days" || key == "start_day") {
						ok = numbers(value, v, 1) && whole(v[0]) && v[0] >= 0;
						if (ok) {
							(key == "season_days" ? next.calendar.season_days
							 : key == "year_days" ? next.calendar.year_days
												  : next.calendar.start_day)
									= int(v[0]);
						}
					} else if (key == "day_length") {
						ok = numbers(value, v, 2);
						if (ok) {
							next.calendar.day_mid = float(v[0]);
							next.calendar.day_amp = float(v[1]);
						}
					} else if (key == "sun_peak") {
						ok = numbers(value, v, 2);
						if (ok) {
							next.calendar.peak_mid = float(v[0]);
							next.calendar.peak_amp = float(v[1]);
						}
					} else if (key == "summer_phase") {
						ok = numbers(value, v, 1);
						if (ok) {
							next.calendar.summer_phase = float(v[0]);
						}
					} else {
						ok = false;
					}
					ok = ok && next.calendar.year_days > 0;
				} else if (cmd == "moons") {
					if (key == "lunar_days" || key == "lunar_start") {
						ok = numbers(value, v, 1) && whole(v[0]) && v[0] >= 0;
						if (ok) {
							(key == "lunar_days" ? next.moons.lunar_days : next.moons.lunar_start) = int(v[0]);
						}
					} else if (key == "trammel") {
						ok = numbers(value, v, 3) && whole(v[0]) && whole(v[1]) && whole(v[2]) && v[0] > 0;
						for (size_t i = 0; ok && i < 3; i++) {
							next.moons.trammel[i] = int(v[i]);
						}
					} else if (key == "felucca") {
						ok = numbers(value, v, 14);
						for (size_t i = 0; ok && i < 14; i++) {
							ok                    = whole(v[i]) && v[i] >= 0 && v[i] < 8;
							next.moons.felucca[i] = int(v[i]);
						}
					} else {
						ok = false;
					}
					ok = ok && next.moons.lunar_days > 0;
				} else if (cmd == "sky") {
					Sky& s = next.sky;
					if (key == "day") {
						ok = rgb(value, s.day);
					} else if (key == "night") {
						ok = rgb(value, s.night);
					} else if (key == "bounce_day") {
						ok = rgb(value, s.bounce_day);
					} else if (key == "bounce_night") {
						ok = rgb(value, s.bounce_night);
					} else if (key == "sun_noon") {
						ok = rgb(value, s.sun_noon);
					} else if (key == "sun_sunset") {
						ok = rgb(value, s.sun_sunset);
					} else if (key == "still_moon") {
						ok = rgb(value, s.still_moon);
					} else if (key == "moon_colour0" || key == "moon_colour1") {
						ok = rgb(value, s.moon_colour[key.back() - '0']);
					} else if (key == "sun_gain") {
						ok = numbers(value, v, 1);
						if (ok) {
							s.sun_gain = float(v[0]);
						}
					} else if (key == "moon_peak" || key == "moon_gain") {
						ok = numbers(value, v, 2);
						for (size_t i = 0; ok && i < 2; i++) {
							(key == "moon_peak" ? s.moon_peak : s.moon_gain)[i] = float(v[i]);
						}
					} else {
						ok = false;
					}
				} else if (cmd == "climate") {
					if (key == "history_hours") {
						ok = numbers(value, v, 1) && whole(v[0]) && v[0] >= 0;
						if (ok) {
							next.climate.history_hours = int(v[0]);
						}
					} else {
						ok = false;
					}
				} else if (cmd == "palettes") {
					if (key == "day" || key == "lightning") {
						ok = numbers(value, v, 1) && whole(v[0]) && v[0] >= 0;
						if (ok) {
							(key == "day" ? next.palettes.day : next.palettes.lightning) = int(v[0]);
						}
					} else if (key == "replace") {
						ok = numbers(value, v, 1, true);
						next.palettes.replace.clear();
						for (size_t i = 0; ok && i < v.size(); i++) {
							ok = whole(v[i]) && v[i] >= 0;
							next.palettes.replace.push_back(int(v[i]));
						}
					} else {
						ok = false;
					}
				} else if (cmd == "shore") {
					if (key == "sandy") {
						ok = numbers(value, v, 3);
						for (size_t i = 0; ok && i < 3; i++) {
							next.shore.sandy[i] = int(v[i]);
						}
					} else if (key == "grassy") {
						ok = numbers(value, v, 2);
						for (size_t i = 0; ok && i < 2; i++) {
							next.shore.grassy[i] = int(v[i]);
						}
					} else {
						ok = false;
					}
				}
			}
			ok = ok && any;
		}
		if (ok) {
			*this = next;
		} else {
			log << name << ':' << lineno << ": can't understand '" << line << "'" << std::endl;
		}
	}
}
