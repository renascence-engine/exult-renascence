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
#ifndef INCL_TEXT_UTF8_H
#define INCL_TEXT_UTF8_H
#include <cstddef>
#include <string>
#include <string_view>
#include <vector>

/*
 *  Pure UTF-8 helpers: no globals, no SDL, no game state. Nothing here is called by the engine yet.
 *
 *  Decoding follows the Unicode "maximal subpart" rule: an invalid or truncated sequence becomes one U+FFFD for
 *  each maximal prefix of a well-formed sequence (at least one byte), so the decoder always advances. Overlong
 *  forms, surrogates (U+D800..U+DFFF) and values above U+10FFFF are invalid.
 */
namespace Text_utf8 {
	constexpr char32_t replacement = 0xFFFD;
	// Decode the code point starting at text[pos] (pos < text.size()). Sets 'length' to the bytes consumed (at
	// least 1) and returns the code point, or U+FFFD for an invalid sequence.
	char32_t decode_one(std::string_view text, size_t pos, size_t& length);
	// Decode all of text. 'offsets', when given, receives the byte offset of every code point plus a final
	// entry equal to text.size(), so offsets.size() == result.size() + 1.
	std::u32string decode(std::string_view text, std::vector<size_t>* offsets = nullptr);
	// Append the UTF-8 form of cp to out. A surrogate or value above U+10FFFF is written as U+FFFD.
	void        encode(char32_t cp, std::string& out);
	std::string encode(std::u32string_view text);
	// True if every byte of text belongs to a valid sequence.
	bool validate(std::string_view text);
	// Number of code points in text (an invalid sequence counts as one).
	size_t count(std::string_view text);
	// The largest n <= max_bytes such that text.substr(0, n) ends on a code point boundary (an invalid sequence
	// is one unit, as decode() sees it). Never splits a sequence; n == text.size() when it all fits.
	size_t truncate_bytes(std::string_view text, size_t max_bytes);
	// True for the code points that extend the cluster of the character before them: combining marks, variation
	// selectors, zero width (non-)joiner and emoji modifiers. This is a compact table for caret movement and
	// truncation, not the full Unicode grapheme cluster algorithm (Hangul syllable composition and emoji
	// ZWJ sequences are not joined; each such part is its own cluster).
	bool is_cluster_extender(char32_t cp);
	// Byte offset of the start of the next cluster after the one that starts at pos (text.size() at the end).
	// CR LF is one cluster.
	size_t cluster_next(std::string_view text, size_t pos);
	// Byte offset of the start of the cluster that ends at pos (0 at the start). pos must be a code point
	// boundary (as returned by decode offsets, cluster_next or truncate_bytes).
	size_t cluster_prev(std::string_view text, size_t pos);
}    // namespace Text_utf8
#endif
