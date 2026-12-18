/*
 *  cheat_weather.cc - Set the weather and the time of day (cheat window).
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
#include "cheat_weather.h"

#include "cheat.h"
#include "effects.h"
#include "egg.h"
#include "gameclk.h"
#include "gamewin.h"
#include "relit/lightrender.h"
#include "shadedweather.h"

#include <algorithm>
#include <memory>

namespace Cheat_weather {
	namespace {
		constexpr const char* kind_keys[kind_count]          = {"clear", "cloudy", "overcast", "fog", "rain", "storm", "snow"};
		constexpr const char* tod_keys[time_of_day_count]    = {"dawn", "noon", "dusk", "night"};
		constexpr int         tod_hours[time_of_day_count]   = {5, 12, 20, 23};
		constexpr const char* ground_keys[ground_kind_count] = {"dry", "wet", "snow", "ice"};
		bool                  keep_weather                   = false;    // Session only.

		// Add a kind to the weather already running (Keep current weather). Egg_object::set_weather
		// clears the weather when a kind other than fog starts, so the effects are added directly;
		// a kind that is already running is left as it is.
		void add_kind(Effects_manager* eman, Kind kind, int len) {
			const int minutes = len ? len : 6000;
			switch (kind) {
			case Kind::clear:
				break;
			case Kind::cloudy:
				if (!eman->has_weather_num(6)) {
					eman->add_effect(std::make_unique<Clouds_effect>(minutes, 0, nullptr, 6));
				}
				break;
			case Kind::overcast:
				if (!eman->has_weather_num(5)) {
					eman->add_effect(std::make_unique<Clouds_effect>(minutes, 0, nullptr, 5));
				}
				break;
			case Kind::fog:
				if (!eman->has_weather_num(4)) {
					eman->add_effect(std::make_unique<Fog_effect>(minutes, 0));
				}
				break;
			case Kind::rain: {
				Shaded_weather_input in;
				eman->get_shaded_weather(in);
				if (!in.rain && !eman->has_weather_num(2)) {
					eman->start_rain(minutes);
				}
				break;
			}
			case Kind::storm:
				if (!eman->has_weather_num(2)) {
					eman->add_effect(std::make_unique<Storm_effect>(minutes, 0));
				}
				break;
			case Kind::snow:
				if (!eman->has_weather_num(1)) {
					eman->add_effect(std::make_unique<Snowstorm_effect>(minutes, 0));
				}
				break;
			}
		}
	}    // namespace

	const char* key(Kind kind) {
		return kind_keys[int(kind)];
	}

	bool from_key(const std::string& name, Kind& kind) {
		for (int i = 0; i < kind_count; i++) {
			if (name == kind_keys[i]) {
				kind = Kind(i);
				return true;
			}
		}
		return false;
	}

	int game_minutes(int real_minutes) {
		if (real_minutes <= 0) {
			return 0;
		}
		// One game minute is ticks_per_minute frames of std_delay ms.
		const int minute_ms = std::max(Game_window::get_instance()->get_std_delay(), 1) * ticks_per_minute;
		return std::max(1, real_minutes * 60000 / minute_ms);
	}

	void set_keep_current(bool keep) {
		keep_weather = keep;
	}

	bool keep_current() {
		return keep_weather;
	}

	bool stop() {
		if (!cheat()) {
			return false;
		}
		Game_window::get_instance()->get_effects()->remove_weather_effects();
		return true;
	}

	bool start(Kind kind, int real_minutes) {
		if (!cheat()) {
			return false;
		}
		Effects_manager* eman = Game_window::get_instance()->get_effects();
		const int        len  = game_minutes(real_minutes);
		if (keep_weather && kind != Kind::clear) {
			add_kind(eman, kind, len);
			return true;
		}
		// One kind at a time; this also clears what an egg started.
		eman->remove_weather_effects();
		switch (kind) {
		case Kind::clear:
			break;
		case Kind::cloudy:
			Egg_object::set_weather(6, len);
			break;
		case Kind::overcast:
			Egg_object::set_weather(5, len);
			break;
		case Kind::fog:
			Egg_object::set_weather(4, len);
			break;
		case Kind::rain:
			eman->start_rain(len ? len : 6000);
			break;
		case Kind::storm:
			Egg_object::set_weather(2, len);
			break;
		case Kind::snow:
			Egg_object::set_weather(1, len);
			break;
		}
		return true;
	}

	const char* key(Time_of_day tod) {
		return tod_keys[int(tod)];
	}

	bool from_key(const std::string& name, Time_of_day& tod) {
		for (int i = 0; i < time_of_day_count; i++) {
			if (name == tod_keys[i]) {
				tod = Time_of_day(i);
				return true;
			}
		}
		return false;
	}

	int hour_of(Time_of_day tod) {
		return tod_hours[int(tod)];
	}

	bool set_time(int hour, int minute) {
		if (!cheat() || hour < 0 || hour > 23 || minute < 0 || minute > 59) {
			return false;
		}
		Game_window* gwin = Game_window::get_instance();
		Game_clock*  clk  = gwin->get_clock();
		clk->set_ticks(0);
		clk->set_minute(minute);
		clk->set_hour(hour);
		clk->reset_palette();
		gwin->schedule_npcs(hour);
		return true;
	}

	const char* key(Ground_kind kind) {
		return ground_keys[int(kind)];
	}

	bool from_key(const std::string& name, Ground_kind& kind) {
		for (int i = 0; i < ground_kind_count; i++) {
			if (name == ground_keys[i]) {
				kind = Ground_kind(i);
				return true;
			}
		}
		return false;
	}

	bool set_ground(Ground_kind kind) {
		Game_window* gwin = Game_window::get_instance();
		if (!cheat() || !gwin->is_hd_lighting_on()) {
			return false;
		}
		Light_frame& frame = Light_frame::get();
		frame.ground_held  = true;
		frame.wetness      = kind == Ground_kind::wet || kind == Ground_kind::ice ? 1.0f : 0.0f;
		frame.snow_cover   = kind == Ground_kind::snow ? 1.0f : 0.0f;
		frame.ice          = kind == Ground_kind::ice ? 1.0f : 0.0f;
		gwin->set_all_dirty();
		return true;
	}

	bool release_ground() {
		Game_window* gwin = Game_window::get_instance();
		if (!cheat() || !gwin->is_hd_lighting_on()) {
			return false;
		}
		Light_frame::get().ground_held = false;
		gwin->set_all_dirty();
		return true;
	}
}    // namespace Cheat_weather
