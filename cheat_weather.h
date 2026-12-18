/*
 *  cheat_weather.h - Set the weather and the time of day (cheat window).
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
#ifndef CHEAT_WEATHER_H
#define CHEAT_WEATHER_H 1
#include <string>

/*
 *  Starts Exult's own weather effects on demand, and sets the clock to a
 *  time of day. Used by the themed cheat window and its tests; nothing here
 *  runs unless cheats are on.
 */
namespace Cheat_weather {
	enum class Kind {
		clear,       // No weather.
		cloudy,      // Weather 6: clouds.
		overcast,    // Weather 5: overcast.
		fog,         // Weather 4.
		rain,        // Clouds and rain, no lightning.
		storm,       // Weather 2: clouds, rain and lightning.
		snow         // Weather 1: clouds and snow.
	};
	constexpr int kind_count = 7;
	// Names used in scripts ("clear", "cloudy", "overcast", "fog", "rain", "storm", "snow").
	const char* key(Kind kind);
	bool        from_key(const std::string& name, Kind& kind);
	// Keep current weather (this session only, off at start): starting a kind then adds it
	// to what is running, so snow, rain or a storm can have fog on top. Off: one kind at a time.
	void set_keep_current(bool keep);
	bool keep_current();
	// Real-time minutes the weather lasts; 0 is until changed.
	// False (and nothing done) with cheats off.
	bool start(Kind kind, int real_minutes);
	// Remove every weather effect. False with cheats off.
	bool stop();
	// Game minutes that last real_minutes (0 gives 0, the engine's "continuous").
	int game_minutes(int real_minutes);
	enum class Time_of_day {
		dawn,
		noon,
		dusk,
		night
	};
	constexpr int time_of_day_count = 4;
	const char*   key(Time_of_day tod);
	bool          from_key(const std::string& name, Time_of_day& tod);
	// The hour each time of day sets (5, 12, 20, 23).
	int hour_of(Time_of_day tod);
	// Set the hour and minute of the current day as the Next time period key does:
	// the palette and the NPCs' schedules follow, the weather is left alone.
	// False with cheats off or hour/minute out of range.
	bool set_time(int hour, int minute);
	// The state of the ground at once (Relit's weather on the ground; a no-op without Relit mode).
	enum class Ground_kind {
		dry,
		wet,
		snow,
		ice
	};
	constexpr int ground_kind_count = 4;
	const char*   key(Ground_kind kind);
	bool          from_key(const std::string& name, Ground_kind& kind);
	// Hold the ground wet, snow-covered, frozen over or dry, instead of waiting for the weather to
	// settle it. False with cheats off or Relit light off.
	bool set_ground(Ground_kind kind);
	// Let the weather and the climate decide again. False with cheats off or Relit light off.
	bool release_ground();
}    // namespace Cheat_weather
#endif
