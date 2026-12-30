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
/*
 *  Unit test for Font_map_runes (shapes/font_map_runes.cc) and the "runes" section of data/fonts/font_map.txt
 *  (issue #980). No SDL, no game state: the test reads the data file itself.
 */
#include "shapes/font_map_runes.h"

#include <cstdlib>
#include <fstream>
#include <iostream>
#include <string>
#include <vector>

#ifndef TEXT_SRCDIR
#	define TEXT_SRCDIR "."
#endif

static int failures = 0;
#define CHECK(cond)                                                                    \
	do {                                                                               \
		if (!(cond)) {                                                                 \
			std::cerr << __FILE__ << ":" << __LINE__ << ": CHECK failed: " #cond "\n"; \
			++failures;                                                                \
		}                                                                              \
	} while (0)

// The ':' entries of one %%section of a msgfile-format text file, as Text_msg_file_reader returns them.
static std::vector<std::string> section_entries(const std::string& path, const std::string& name, bool& found) {
	std::ifstream            file(path);
	std::vector<std::string> entries;
	std::string              line;
	bool                     inside = false;
	found                           = false;
	while (std::getline(file, line)) {
		if (!line.empty() && line.back() == '\r') {
			line.pop_back();
		}
		if (line == "%%section " + name) {
			inside = true;
			found  = true;
		} else if (line == "%%endsection") {
			inside = false;
		} else if (inside && !line.empty() && line[0] == ':') {
			entries.push_back(line.substr(1));
		}
	}
	return entries;
}

static void test_data_file() {
	const std::string path = std::string(TEXT_SRCDIR) + "/data/fonts/font_map.txt";
	bool              found;
	const auto        entries = section_entries(path, "runes", found);
	CHECK(found);
	Font_map_runes::Table table;
	CHECK(Font_map_runes::parse(entries, table) == entries.size());    // every entry parses
	CHECK(entries.size() == 36);

	// marzojr's runes.txt: Latin letter or symbol, then the rune(s) the rune fonts draw for it.
	const struct {
		char        byte;
		const char* rune;
	} expected[] = {
			{'a',     "\u16AB"},
            {'b',     "\u16D2"},
            {'c',     "\u16B3"},
            {'d',     "\u16DE"},
            {'e',     "\u16D6"},
            {'f',     "\u16A0"},
			{'g',     "\u16B7"},
            {'h',     "\u16B9"},
            {'i',     "\u16C1"},
            {'j',     "\u16F3"},
            {'j',     "\u2C17"},
            {'k',     "\u16F1"},
			{'k',     "\u16F7"},
            {'l',     "\u16DA"},
            {'m',     "\u16D7"},
            {'n',     "\u16BE"},
            {'o',     "\u16A9"},
            {'p',     "\u16D5"},
			{'q',     "\u16B4"},
            {'r',     "\u16B1"},
            {'s',     "\u16CB"},
            {'t',     "\u16CF"},
            {'u',     "\u16A2"},
            {'v', "\U00010321"},
			{'w',     "\u16BB"},
            {'x',     "\u16E3"},
            {'y',     "\u16A5"},
            {'z',     "\u16C9"},
            {'(',     "\u16A6"},
            {')',     "\u16DD"},
			{'*',     "\u16DF"},
            {'+',     "\u16E0"},
            {',',     "\u16E5"},
            {'|',     "\u00B7"},
            {'|',     "\u16EB"},
            {':',     "\u16EC"},
	};

	for (const auto& row : expected) {
		const auto it = table.find(row.rune);
		CHECK(it != table.end());
		if (it != table.end() && it->second != row.byte) {
			std::cerr << "rune for '" << row.byte << "' maps to '" << it->second << "'\n";
			++failures;
		}
	}
	// The escapes ucc writes for the rune ligatures (\{th} \{ee} \{ng} \{ea} \{st} \{dot}) are the same bytes.
	std::string text = "\u16A6\u16DD\u16DF\u16E0\u16E5\u16EB";
	Font_map_runes::translate(table, text);
	CHECK(text == "()*+,|");
	// A sign line: runes become Latin bytes, ASCII and unmapped characters are kept.
	text = "\u16CF\u16B9\u16D6 \u16CB\u16D6\u16B1\u16D5\u16D6\u16BE\u16CF \u00E9!";
	Font_map_runes::translate(table, text);
	CHECK(text == "the serpent \u00E9!");
	// The stock sections stay as they were: no rune in the builtin or original maps (they are read by
	// translate_utf8_to_font_hex, which must not change).
	for (const char* name : {"builtin", "original"}) {
		const auto stock = section_entries(path, name, found);
		CHECK(found);
		for (const auto& entry : stock) {
			CHECK(entry.compare(0, 2, "E1") != 0 && entry.compare(0, 2, "F0") != 0 && entry.compare(0, 4, "C2B7") != 0);
		}
	}
}

static void test_parse_and_translate() {
	Font_map_runes::Table table;
	// Bad entries are skipped: no slash, odd digits, non-hex, a 1-byte or 5-byte key, a value that is not one byte.
	const std::vector<std::string> bad
			= {"E19AAB", "E19AA/61", "E19AZZ/61", "41/61", "F09F9880AA/61", "E19AAB/6", "E19AAB/6161", ""};
	CHECK(Font_map_runes::parse(bad, table) == 0);
	CHECK(table.empty());
	std::string untouched = "\u16AB";
	Font_map_runes::translate(table, untouched);    // an empty table changes nothing
	CHECK(untouched == "\u16AB");
	// A later entry replaces an earlier one (a patch font_map.txt overrides the base).
	CHECK(Font_map_runes::parse({"E19AAB/61", "e19aab/41", "F0908CA1/76"}, table) == 3);
	CHECK(table.size() == 2);
	std::string text = "\u16AB\U00010321";
	Font_map_runes::translate(table, text);
	CHECK(text == "Av");
	// Truncated and invalid sequences are kept byte for byte.
	std::string       broken = std::string("\xE1\x9A", 2) + "x\xFF";
	const std::string copy   = broken;
	Font_map_runes::translate(table, broken);
	CHECK(broken == copy);
}

int main() try {
	test_data_file();
	test_parse_and_translate();
	if (failures) {
		std::cerr << failures << " check(s) failed\n";
		return EXIT_FAILURE;
	}
	std::cout << "font_map_runes_test: all checks passed\n";
	return EXIT_SUCCESS;
} catch (...) {
	std::cerr << "font_map_runes_test: unexpected exception\n";
	return 2;
}
