/*
 *  gameclk.h - Keep track of time.
 *
 *  Copyright (C) 2000-2022  The Exult Team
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

#ifndef GAMECLK_H
#define GAMECLK_H 1

#include "palette.h"
#include "palette_rules.h"
#include "sun_tint.h"
#include "tqueue.h"

#include <memory>

/*
 *  The number of times that the game clock ticks in one game minute.
 */
const int ticks_per_minute = 25;

/*
 *  Keep track of time, and of the palette for a given time.
 */
class Game_clock : public Time_sensitive {
	Time_queue*                         tqueue;                 // The time queue.
	short                               hour, minute, ticks;    // Time (0-23, 0-59).
	int                                 day;                    // Keep track of days played.
	int                                 light_source_level;     // Last set light source level.
	int                                 old_light_level;        // Last set light source level.
	bool                                old_special_light;      // Last set light source level.
	bool                                old_infravision;        // If infravision was on last time.
	bool                                old_invisible;          // If invisibility was on last time.
	int                                 dungeon;                // Last set 'in_dungeon' value.
	int                                 overcast;               // >0 if day is overcast (e.g., from a storm).
	bool                                was_overcast;
	int                                 fog;    // >0 if there is fog.
	bool                                was_foggy;
	std::unique_ptr<Palette_transition> transition;    // For smooth palette transitions.
	unsigned short                      time_rate;
	Palette_rules::Rules                palette_rules;    // From <PATCH>/palette_rules.txt; empty means stock.
	int                                 mood;             // Usecode mood for the palette rules, 0 = none.
	int                                 mood_fade;        // Minutes to fade the next mood change (0 = rule's own).
	int                                 rule_target;      // Palette chosen at the last evaluation, -1 = none yet.
	int                                 rule_fade;        // Fade of the rule that was last in force.
	int                                 dim_max;          // Player's darkness limit, percent.
	// The sun's colour (sun_tint.h): the palette tint of Classic and Enhanced, and the light fade.
	class Light_fade;
	Sun_tint::Ramp              sun_ramp;                // From sun_tint.txt; empty: the option is off or has no data.
	bool                        sun_enabled  = false;    // config/video/sun_tint/enabled
	bool                        sun_fade     = false;    // ... fade: lamp and spell palette switches fade.
	bool                        sun_log      = false;    // EXULT_SUN_TINT_LOG: say what the tint and fades do.
	float                       sun_strength = 0.6f;     // ... strength, 0..1.
	bool                        tint_ok      = false;    // The palette in force takes the tint.
	Sun_tint::Rgb               tint_target;             // What the tint should be now.
	Sun_tint::Rgb               tint_now;                // What is applied (eases to tint_target).
	std::unique_ptr<Light_fade> light_fade;
	Sun_tint::Rgb               wanted_tint() const;
	void                        update_sun_colour();
	void                        ease_tint(bool immediate, bool show = true);
	void                        end_light_fade(int palette);
	// Sleep with time passing: a palette shown for a time the clock does not have.
	std::unique_ptr<Palette_transition> preview;
	int                                 preview_hour    = -1;
	int                                 preview_from    = -1;
	int                                 preview_to      = -1;
	bool                                previewing      = false;
	bool                                preview_applied = false;    // Preview palette is on screen.
	bool                                apply_direct    = false;    // Next palette update applies at once.
	int                                 view_hour       = 0;        // The time shown while previewing.
	int                                 view_minute     = 0;
	void                                set_time_palette(bool force);
	int                                 apply_palette_rules(int slot, int hour, int weather, bool bypass, int* fade) const;
	void                                set_light_source_level(int lev);
	void                                check_hunger() const;

public:
	Game_clock(Time_queue* tq);
	~Game_clock() override;
	int get_hour() const {
		return hour;
	}

	void set_hour(int h) {
		hour = h;
	}

	int get_minute() const {
		return minute;
	}

	void set_minute(int m) {
		minute = m;
	}

	int get_ticks() const {
		return ticks;
	}

	void set_ticks(int m) {
		ticks = m;
	}

	int get_day() const {
		return day;
	}

	void set_day(int d) {
		day = d;
	}

	unsigned long get_total_hours() const {    // Get total # hours.
		return day * 24 + hour;
	}

	unsigned long get_total_minutes() const {
		return get_total_hours() * 60 + minute;
	}

	// Show the palette of a time that is not the clock's, leaving the clock and
	// every palette field untouched.  The palette updates the clock would do
	// meanwhile are held back until end_preview().  See sleep_time.h.
	void preview_time(int hour, int minute, int ticks);
	void end_preview();

	// The time the screen shows: the preview's while a sleep lapse runs, else the clock's.  For the light only.
	int get_view_hour() const {
		return previewing ? view_hour : hour;
	}

	int get_view_minute() const {
		return previewing ? view_minute : minute;
	}
	void set_palette();    // Set palette for current hour.
	void reset_palette();

	// Set light source.  MUST be fast,
	//   since it's called during paint().
	void set_light_source(int lev, int dun) {
		if (lev != light_source_level || dun != dungeon) {
			set_light_source_level(lev);
		}
	}

	void reset() {
		overcast = fog = 0;
		was_overcast = was_foggy = false;
		old_special_light        = false;
		old_infravision          = false;
		old_invisible            = false;
		dungeon                  = 255;
		mood                     = 0;
		mood_fade                = 0;
		rule_target              = -1;
		rule_fade                = 0;
		transition.reset();
		cancel_light_fade();
	}

	// The sun's colour over the palettes and the 0.6 s light fade. Off or no data: stock.
	void reload_sun_tint(bool show);
	void cancel_light_fade();

	// Palette rules (palette_rules.txt). Missing file or option off: stock.
	void load_palette_rules();

	bool has_palette_rules() const {
		return !palette_rules.empty();
	}

	void check_palette_rules();    // Re-evaluate; called once per game minute.

	int get_mood() const {
		return mood;
	}

	void set_mood(int new_mood, int fade_minutes);
	void restore_mood(int saved_mood);    // From a save: no palette evaluation.

	bool is_overcast() const {
		return overcast > 0;
	}

	bool is_foggy() const {
		return fog > 0;
	}

	void set_overcast(bool onoff);      // Start/end cloud cover.
	void set_fog(bool onoff);           // Start/end cloud cover.
	void increment(int num_minutes);    // Increment clock.
	void handle_event(unsigned long curtime, uintptr udata) override;
	void fake_next_period();    // For debugging.

	int get_time_rate() const {
		return time_rate;
	}

	void set_time_rate(int i) {
		time_rate = i > 0 ? i : 1;
	}
};

#endif /* INCL_GAMECLK */
