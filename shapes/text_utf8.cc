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
#include "text_utf8.h"

#include <iterator>

namespace Text_utf8 {
	// True when decode_one returned U+FFFD for a genuine EF BF BD, not for an invalid sequence.
	static bool is_invalid(std::string_view text, size_t pos, char32_t cp, size_t length) {
		return cp == replacement && !(length == 3 && text.compare(pos, 3, "\xEF\xBF\xBD") == 0);
	}

	char32_t decode_one(std::string_view text, size_t pos, size_t& length) {
		const auto byte = [&](size_t i) {
			return static_cast<unsigned char>(text[i]);
		};
		const size_t   left = text.size() - pos;
		const unsigned lead = byte(pos);
		length              = 1;
		if (lead < 0x80) {
			return lead;
		}
		size_t   needed;
		char32_t cp;
		unsigned low  = 0x80;    // Range allowed for the first continuation byte.
		unsigned high = 0xBF;
		if (lead >= 0xC2 && lead <= 0xDF) {
			needed = 1;
			cp     = lead & 0x1F;
		} else if (lead >= 0xE0 && lead <= 0xEF) {
			needed = 2;
			cp     = lead & 0x0F;
			if (lead == 0xE0) {
				low = 0xA0;
			} else if (lead == 0xED) {
				high = 0x9F;
			}
		} else if (lead >= 0xF0 && lead <= 0xF4) {
			needed = 3;
			cp     = lead & 0x07;
			if (lead == 0xF0) {
				low = 0x90;
			} else if (lead == 0xF4) {
				high = 0x8F;
			}
		} else {
			return replacement;    // Continuation byte, 0xC0, 0xC1 or 0xF5..0xFF.
		}
		for (size_t i = 1; i <= needed; ++i) {
			if (i >= left) {
				return replacement;    // Truncated: the prefix so far is one unit.
			}
			const unsigned next = byte(pos + i);
			if (next < (i == 1 ? low : 0x80) || next > (i == 1 ? high : 0xBF)) {
				return replacement;
			}
			cp     = (cp << 6) | (next & 0x3F);
			length = i + 1;
		}
		return cp;
	}

	std::u32string decode(std::string_view text, std::vector<size_t>* offsets) {
		std::u32string result;
		result.reserve(text.size());
		if (offsets) {
			offsets->clear();
			offsets->reserve(text.size() + 1);
		}
		for (size_t pos = 0; pos < text.size();) {
			size_t length;
			if (offsets) {
				offsets->push_back(pos);
			}
			result.push_back(decode_one(text, pos, length));
			pos += length;
		}
		if (offsets) {
			offsets->push_back(text.size());
		}
		return result;
	}

	void encode(char32_t cp, std::string& out) {
		if (cp > 0x10FFFF || (cp >= 0xD800 && cp <= 0xDFFF)) {
			cp = replacement;
		}
		if (cp < 0x80) {
			out.push_back(static_cast<char>(cp));
		} else if (cp < 0x800) {
			out.push_back(static_cast<char>(0xC0 | (cp >> 6)));
			out.push_back(static_cast<char>(0x80 | (cp & 0x3F)));
		} else if (cp < 0x10000) {
			out.push_back(static_cast<char>(0xE0 | (cp >> 12)));
			out.push_back(static_cast<char>(0x80 | ((cp >> 6) & 0x3F)));
			out.push_back(static_cast<char>(0x80 | (cp & 0x3F)));
		} else {
			out.push_back(static_cast<char>(0xF0 | (cp >> 18)));
			out.push_back(static_cast<char>(0x80 | ((cp >> 12) & 0x3F)));
			out.push_back(static_cast<char>(0x80 | ((cp >> 6) & 0x3F)));
			out.push_back(static_cast<char>(0x80 | (cp & 0x3F)));
		}
	}

	std::string encode(std::u32string_view text) {
		std::string result;
		result.reserve(text.size());
		for (const char32_t cp : text) {
			encode(cp, result);
		}
		return result;
	}

	bool validate(std::string_view text) {
		for (size_t pos = 0; pos < text.size();) {
			size_t         length;
			const char32_t cp = decode_one(text, pos, length);
			if (is_invalid(text, pos, cp, length)) {
				return false;
			}
			pos += length;
		}
		return true;
	}

	size_t count(std::string_view text) {
		size_t result = 0;
		for (size_t pos = 0; pos < text.size(); ++result) {
			size_t length;
			decode_one(text, pos, length);
			pos += length;
		}
		return result;
	}

	size_t truncate_bytes(std::string_view text, size_t max_bytes) {
		if (max_bytes >= text.size()) {
			return text.size();
		}
		// Walk forward so an invalid byte is one unit exactly as decode() sees it.
		size_t pos = 0;
		while (pos < text.size()) {
			size_t length;
			decode_one(text, pos, length);
			if (pos + length > max_bytes) {
				break;
			}
			pos += length;
		}
		return pos;
	}

	bool is_cluster_extender(char32_t cp) {
		struct Range {
			char32_t first;
			char32_t last;
		};

		constexpr static Range ranges[] = {
				{ 0x0300,  0x036F}, // Combining Diacritical Marks
				{ 0x0483,  0x0489}, // Cyrillic combining
				{ 0x0591,  0x05BD}, // Hebrew points
				{ 0x05BF,  0x05BF},
                { 0x05C1,  0x05C2},
                { 0x05C4,  0x05C5},
                { 0x05C7,  0x05C7},
                { 0x0610,  0x061A}, // Arabic marks
				{ 0x064B,  0x065F},
                { 0x0670,  0x0670},
                { 0x06D6,  0x06DC},
                { 0x06DF,  0x06E4},
                { 0x06E7,  0x06E8},
				{ 0x06EA,  0x06ED},
                { 0x1AB0,  0x1AFF}, // Combining Diacritical Marks Extended
				{ 0x1DC0,  0x1DFF}, // Combining Diacritical Marks Supplement
				{ 0x200C,  0x200D}, // Zero width non-joiner and joiner
				{ 0x20D0,  0x20FF}, // Combining marks for symbols
				{ 0x302A,  0x302F}, // Ideographic tone marks
				{ 0x3099,  0x309A}, // Kana voiced and semi-voiced marks
				{ 0xFE00,  0xFE0F}, // Variation selectors
				{ 0xFE20,  0xFE2F}, // Combining half marks
				{0x1F3FB, 0x1F3FF}, // Emoji modifiers
				{0xE0020, 0xE007F}, // Tag characters
				{0xE0100, 0xE01EF}, // Variation selectors supplement
		};
		// Binary search over the sorted table.
		size_t low  = 0;
		size_t high = std::size(ranges);
		while (low < high) {
			const size_t mid = (low + high) / 2;
			if (cp < ranges[mid].first) {
				high = mid;
			} else if (cp > ranges[mid].last) {
				low = mid + 1;
			} else {
				return true;
			}
		}
		return false;
	}

	size_t cluster_next(std::string_view text, size_t pos) {
		if (pos >= text.size()) {
			return text.size();
		}
		size_t         length;
		const char32_t first = decode_one(text, pos, length);
		pos += length;
		if (first == U'\r' && pos < text.size() && text[pos] == '\n') {
			return pos + 1;
		}
		while (pos < text.size()) {
			const char32_t cp = decode_one(text, pos, length);
			if (is_invalid(text, pos, cp, length)) {
				break;    // An invalid byte is never an extender.
			}
			if (!is_cluster_extender(cp)) {
				break;
			}
			pos += length;
		}
		return pos;
	}

	size_t cluster_prev(std::string_view text, size_t pos) {
		if (pos == 0) {
			return 0;
		}
		if (pos > text.size()) {
			pos = text.size();
		}
		// Find the cluster start by walking forward from the nearest safe point. Starting at 0 is always right
		// and keeps the function simple; names, entries and lines are short.
		size_t start = 0;
		for (size_t next = cluster_next(text, start); next < pos; next = cluster_next(text, start)) {
			start = next;
		}
		return start;
	}
}    // namespace Text_utf8
