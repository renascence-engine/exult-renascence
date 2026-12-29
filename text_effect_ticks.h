/**
 ** text_effect_ticks.h - How many ticks a floating text stays on screen.
 **/
/*  Copyright (C) 2026  The Exult Team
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
#ifndef INCL_TEXT_EFFECT_TICKS_H
#define INCL_TEXT_EFFECT_TICKS_H 1

// Pure maths: no game state, no SDL.
namespace Text_effect_ticks {
	constexpr int stock_ticks      = 10;     // What stock Exult always uses.
	constexpr int stock_percent    = 100;    // Config value that means "stock".
	constexpr int max_percent      = 400;
	constexpr int free_chars       = 20;    // Characters that fit in the stock time.
	constexpr int chars_per_tick   = 4;     // Extra characters that earn one more tick.
	constexpr int max_length_ticks = 40;
	constexpr int max_ticks        = 120;

	// Config value `config/gameplay/text_effect_duration` (percent), clamped to 100-400.
	constexpr int Clamp_percent(int percent) {
		return percent < stock_percent ? stock_percent : (percent > max_percent ? max_percent : percent);
	}

	// Ticks a text of 'chars' characters stays up.  At 100% (the default) it is
	// always the stock 10, whatever the length.  Above 100% the time grows with
	// the length (one tick per 4 characters beyond 20, up to 40) and is then
	// multiplied by the percentage, up to 120 ticks.
	constexpr int Ticks(int chars, int percent) {
		const int pct = Clamp_percent(percent);
		if (pct == stock_percent) {
			return stock_ticks;
		}
		int base = stock_ticks;
		if (chars > free_chars) {
			base += (chars - free_chars + chars_per_tick - 1) / chars_per_tick;
		}
		if (base > max_length_ticks) {
			base = max_length_ticks;
		}
		const int ticks = base * pct / 100;
		return ticks > max_ticks ? max_ticks : ticks;
	}
}    // namespace Text_effect_ticks

#endif
