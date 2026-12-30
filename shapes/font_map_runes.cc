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
#include "font_map_runes.h"

namespace Font_map_runes {
	namespace {
		int hex_digit(char c) {
			if (c >= '0' && c <= '9') {
				return c - '0';
			}
			if (c >= 'A' && c <= 'F') {
				return c - 'A' + 10;
			}
			if (c >= 'a' && c <= 'f') {
				return c - 'a' + 10;
			}
			return -1;
		}

		// Hex pairs to bytes; false if the length is odd or a digit is not hex.
		bool hex_to_bytes(std::string_view hex, std::string& out) {
			if (hex.empty() || hex.size() % 2 != 0) {
				return false;
			}
			out.clear();
			for (size_t i = 0; i < hex.size(); i += 2) {
				const int high = hex_digit(hex[i]);
				const int low  = hex_digit(hex[i + 1]);
				if (high < 0 || low < 0) {
					return false;
				}
				out.push_back(static_cast<char>(high * 16 + low));
			}
			return true;
		}
	}    // namespace

	size_t parse(const std::vector<std::string>& entries, Table& table) {
		size_t added = 0;
		for (const auto& entry : entries) {
			const auto slash = entry.find('/');
			if (slash == std::string::npos) {
				continue;
			}
			std::string key;
			std::string value;
			if (!hex_to_bytes(std::string_view(entry).substr(0, slash), key) || key.size() < 2 || key.size() > 4
				|| !hex_to_bytes(std::string_view(entry).substr(slash + 1), value) || value.size() != 1) {
				continue;
			}
			table[key] = value[0];
			++added;
		}
		return added;
	}

	void translate(const Table& table, std::string& text) {
		if (table.empty()) {
			return;
		}
		std::string result;
		result.reserve(text.size());
		size_t i = 0;
		while (i < text.size()) {
			bool matched = false;
			if ((static_cast<unsigned char>(text[i]) & 0x80) != 0) {
				// Keys are 2 to 4 bytes; try the longest first.
				for (size_t length = 4; length >= 2 && !matched; --length) {
					if (i + length > text.size()) {
						continue;
					}
					const auto it = table.find(text.substr(i, length));
					if (it != table.end()) {
						result.push_back(it->second);
						i += length;
						matched = true;
					}
				}
			}
			if (!matched) {
				result.push_back(text[i]);
				++i;
			}
		}
		text = std::move(result);
	}
}    // namespace Font_map_runes
