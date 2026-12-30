/*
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
#ifndef INCL_TEXT_LINEBREAK_H
#define INCL_TEXT_LINEBREAK_H
#include <cstddef>
#include <cstdint>
#include <vector>

/*
 *  Line break opportunities for a run of code points: a subset of Unicode UAX #14 (rules LB2 to LB31) driven by a
 *  generated range table (text_linebreak_data.inc). Pure: no globals except the constant table, no SDL, no game
 *  state. Nothing in the engine calls it yet.
 *
 *  Implemented line break classes: BK CR LF NL SP ZW ZWJ CM WJ GL OP CL CP QU EX IS SY NU AL ID NS BA BB B2 HY HH
 *  IN PR PO HL CB JL JV JT H2 H3, with AI and CJ resolved by Break_rules. SA is CM (Mn, Mc) or AL. Emoji (EB, EM)
 *  are ID, regional indicators and Brahmic aksara classes (RI, AK, AP, AS, VF, VI) are AL, so emoji sequences,
 *  flag pairs and Brahmic orthographic syllables are not kept together. Hangul and ideographs break between
 *  characters (the UAX #14 default). Hanging punctuation is not implemented.
 */
namespace Line_breaker {
	// What a position after a code point allows.
	enum Break : uint8_t {
		no_break  = 0,    // Never break here.
		allowed   = 1,    // Break opportunity.
		mandatory = 2     // Hard break (BK, CR LF, NL) or the end of the text.
	};

	struct Break_rules {
		bool cj_strict      = true;     // CJ (small kana and the like) is NS (true) or ID (false).
		bool ai_ideographic = false;    // AI (ambiguous East Asian) is ID (true) or AL (false).
	};

	// Result: out[i] says whether a line may break after text[i]. out.size() == n; out[n - 1] is mandatory (LB3),
	// and an empty text gives an empty result.
	std::vector<Break> find(const char32_t* text, size_t n, const Break_rules& rules = Break_rules());
}    // namespace Line_breaker
#endif
