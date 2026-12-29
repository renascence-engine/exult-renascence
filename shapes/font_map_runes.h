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
#ifndef INCL_FONT_MAP_RUNES_H
#define INCL_FONT_MAP_RUNES_H
#include <string>
#include <string_view>
#include <unordered_map>
#include <vector>

/*
 *  Rune mappings (issue #980): Unicode runic characters to the byte a rune font draws them with. The rune fonts
 *  (FONTS.VGA 1, 3 and 6 and their SI counterparts) draw Latin letters and a few symbols as runes, so 'a' is the
 *  rune U+16AB and '(' is the "th" rune U+16A6; the table is the "runes" section of data/fonts/font_map.txt
 *  (marzojr's runes.txt). Pure: no globals, no SDL, no game state.
 *
 *  Nothing on a stock text path calls this: translate_utf8_to_font_hex() is unchanged, so text with runic
 *  characters is drawn exactly as before. A surface that draws in a rune font (signs, later phases) applies it.
 */
namespace Font_map_runes {
	// UTF-8 sequence of a runic character -> the font byte (one byte).
	using Table = std::unordered_map<std::string, char>;
	// Add the entries of a "runes" section: each is <UTF-8 hex>/<font byte hex>, for example "E19AAB/61". Entries
	// that do not parse (odd or non-hex digits, a key that is not 2 to 4 bytes, a byte that is not one hex pair)
	// are skipped. A later entry for the same key replaces the earlier one (so a patch font_map.txt overrides).
	// Returns the number of entries added or replaced.
	size_t parse(const std::vector<std::string>& entries, Table& table);
	// Replace every mapped runic character in text by its font byte; every other byte is kept as it is.
	void translate(const Table& table, std::string& text);
}    // namespace Font_map_runes
#endif
