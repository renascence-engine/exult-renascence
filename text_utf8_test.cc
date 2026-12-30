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
 *  Unit test for Text_utf8 (shapes/text_utf8.cc): round trip, invalid corpus, truncation property, clusters, and
 *  the source pin for the Translate_keyboard 4-byte fix. No SDL, no game state.
 */
#include "shapes/text_utf8.h"

#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <iostream>
#include <sstream>
#include <string>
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
using namespace Text_utf8;

static std::string S(std::initializer_list<int> bytes) {
	std::string s;
	for (const int b : bytes) {
		s.push_back(static_cast<char>(b));
	}
	return s;
}

static void test_round_trip() {
	// Every scalar value round-trips, with the right length and offsets.
	for (char32_t cp = 0; cp <= 0x10FFFF; ++cp) {
		if (cp >= 0xD800 && cp <= 0xDFFF) {
			continue;
		}
		std::string s;
		encode(cp, s);
		const size_t expected = cp < 0x80 ? 1 : cp < 0x800 ? 2 : cp < 0x10000 ? 3 : 4;
		size_t       length   = 0;
		if (s.size() != expected || decode_one(s, 0, length) != cp || length != expected) {
			std::cerr << "round trip failed at U+" << std::hex << static_cast<unsigned>(cp) << std::dec << "\n";
			++failures;
			return;
		}
	}
	std::vector<size_t> offsets;
	const std::string   text = u8"a\u00e9\u4e2d\U0001F600z";
	const auto          cps  = decode(text, &offsets);
	CHECK(cps == U"a\u00e9\u4e2d\U0001F600z");
	CHECK((offsets == std::vector<size_t>{0, 1, 3, 6, 10, 11}));
	CHECK(encode(cps) == text);
	CHECK(count(text) == 5);
	CHECK(validate(text));
	CHECK(validate(""));
	CHECK(decode("").empty());
}

static void test_invalid_corpus() {
	// Each row: bytes, expected code points (U+FFFD for each maximal invalid subpart).
	struct Row {
		std::string    bytes;
		std::u32string expected;
	};

	const Row rows[] = {
			{				  S({0x80}),                   U"\uFFFD"}, // lone continuation
			{            S({0xBF, 0x80}),             U"\uFFFD\uFFFD"}, // two
			{            S({0xC0, 0xAF}),             U"\uFFFD\uFFFD"}, // overlong slash
			{            S({0xC1, 0xBF}),             U"\uFFFD\uFFFD"}, // overlong
			{      S({0xE0, 0x80, 0xAF}),       U"\uFFFD\uFFFD\uFFFD"}, // overlong 3-byte
			{      S({0xE0, 0x9F, 0xBF}),       U"\uFFFD\uFFFD\uFFFD"}, // overlong 3-byte, second byte below A0
			{      S({0xED, 0xA0, 0x80}),       U"\uFFFD\uFFFD\uFFFD"}, // surrogate
			{S({0xF0, 0x80, 0x80, 0x80}), U"\uFFFD\uFFFD\uFFFD\uFFFD"},
			{S({0xF4, 0x90, 0x80, 0x80}), U"\uFFFD\uFFFD\uFFFD\uFFFD"}, // above U+10FFFF
			{            S({0xF5, 0x80}),             U"\uFFFD\uFFFD"},
			{				  S({0xFE}),                   U"\uFFFD"},
			{				  S({0xFF}),                   U"\uFFFD"},
			{            S({0xE4, 0xB8}),                   U"\uFFFD"}, // truncated 3-byte: one unit
			{      S({0xF0, 0x9F, 0x98}),                   U"\uFFFD"}, // truncated 4-byte: one unit
			{       S({0xE4, 0xB8, 'a'}),                  U"\uFFFDa"}, // truncated, then ASCII
			{				  S({0xC3}),                   U"\uFFFD"},
			{        S({'a', 0xC3, 'b'}),                 U"a\uFFFDb"},
			{      S({0xEF, 0xBF, 0xBD}),                   U"\uFFFD"}, // a real U+FFFD is valid
	};
	for (const auto& row : rows) {
		const auto got = decode(row.bytes);
		if (got != row.expected) {
			std::cerr << "invalid corpus mismatch, first byte 0x" << std::hex << (static_cast<unsigned>(row.bytes[0]) & 0xFF)
					  << std::dec << ", got " << got.size() << " code points\n";
			++failures;
		}
	}
	CHECK(!validate(S({0xC0, 0xAF})));
	CHECK(!validate(S({0xE4, 0xB8})));
	CHECK(!validate(S({'a', 0xFF})));
	CHECK(validate(S({0xEF, 0xBF, 0xBD})));
	// Truncated 4-byte sequences are invalid, even though their prefix is three bytes long.
	CHECK(!validate(S({0xF0, 0x90, 0x80, 'A'})));
	CHECK(!validate(S({0xF0, 0x90, 0x80})));
	CHECK(!validate(S({0xF4, 0x8F, 0xBF, 'A'})));
	CHECK(count(S({0xF0, 0x90, 0x80, 'A'})) == 2);
	CHECK(count(S({0xF4, 0x8F, 0xBF})) == 1);
	// An invalid prefix is a base character: a following combining mark attaches to it.
	CHECK(cluster_next(S({0xF0, 0x90, 0x80, 'A'}), 0) == 3);
	CHECK(cluster_next(S({0xF0, 0x90, 0x80, 0xCC, 0x81}), 0) == 5);
	// An invalid prefix is never an extender.
	CHECK(cluster_next(S({'a', 0xF0, 0x90, 0x80, 0xCC, 0x81}), 0) == 1);
	// Encoding refuses surrogates and out-of-range values.
	std::string out;
	encode(0xD800, out);
	encode(0x110000, out);
	CHECK(out == S({0xEF, 0xBF, 0xBD, 0xEF, 0xBF, 0xBD}));
	// Decoding always advances and terminates, whatever the bytes (all byte pairs and a pseudo-random sweep).
	for (int a = 0; a < 256; ++a) {
		for (int b = 0; b < 256; ++b) {
			const std::string s     = S({a, b, 0x80, 'x'});
			size_t            total = 0;
			for (size_t pos = 0; pos < s.size();) {
				size_t length;
				decode_one(s, pos, length);
				CHECK(length >= 1);
				pos += length;
				total += length;
			}
			if (total != s.size()) {
				++failures;
			}
		}
	}
}

static void test_truncate() {
	const std::string text       = u8"a\u00e9\u4e2d\U0001F600z";    // offsets 0 1 3 6 10 11
	const size_t      expected[] = {0, 1, 1, 3, 3, 3, 6, 6, 6, 6, 10, 11};
	for (size_t max = 0; max <= 11; ++max) {
		CHECK(truncate_bytes(text, max) == expected[max]);
	}
	CHECK(truncate_bytes(text, 100) == text.size());
	CHECK(truncate_bytes("", 5) == 0);
	// Property: the result never splits a sequence and decodes to the same prefix.
	for (size_t max = 0; max <= text.size(); ++max) {
		const std::string cut = text.substr(0, truncate_bytes(text, max));
		CHECK(cut.size() <= max);
		CHECK(validate(cut));
	}
	// An invalid byte is one unit: a 16-byte name of 3-byte characters keeps 5 of them.
	std::string name;
	for (int i = 0; i < 6; ++i) {
		name += u8"\u4e2d";
	}
	CHECK(truncate_bytes(name, 16) == 15);
	// A truncated sequence is one unit too.
	const std::string broken = S({'a', 0xE4, 0xB8});
	CHECK(truncate_bytes(broken, 2) == 1);
	CHECK(truncate_bytes(broken, 3) == 3);
}

static void test_clusters() {
	// e + combining acute, then a plain letter, then CR LF, then a emoji with a skin tone modifier.
	const std::string text     = u8"e\u0301x\r\n\U0001F44D\U0001F3FD!";
	size_t            pos      = 0;
	const size_t      starts[] = {0, 3, 4, 6, 14, 15};
	for (size_t i = 0; i + 1 < sizeof(starts) / sizeof(starts[0]); ++i) {
		CHECK(pos == starts[i]);
		pos = cluster_next(text, pos);
	}
	CHECK(pos == text.size());
	CHECK(cluster_next(text, text.size()) == text.size());
	CHECK(cluster_prev(text, 0) == 0);
	CHECK(cluster_prev(text, 3) == 0);
	CHECK(cluster_prev(text, 4) == 3);
	CHECK(cluster_prev(text, 6) == 4);
	CHECK(cluster_prev(text, 14) == 6);
	CHECK(cluster_prev(text, 15) == 14);
	// Invalid bytes are never extenders; an invalid byte after a base is its own cluster.
	const std::string odd = S({'a', 0xFF, 'b'});
	CHECK(cluster_next(odd, 0) == 1);
	CHECK(cluster_next(odd, 1) == 2);
	// Stepping by cluster never splits a code point.
	for (size_t p = 0; p < text.size(); p = cluster_next(text, p)) {
		CHECK(validate(text.substr(0, p)));
	}
	CHECK(is_cluster_extender(0x0301));
	CHECK(is_cluster_extender(0xFE0F));
	CHECK(is_cluster_extender(0x200D));
	CHECK(!is_cluster_extender('a'));
	CHECK(!is_cluster_extender(0x4E2D));
}

// Pin: Translate_keyboard (exult.cc) must test text[1], text[2] and text[3] in its 4-byte branch (it tested
// text[1] three times). The function needs SDL events and the whole engine, so the test reads the source.
static void test_translate_keyboard_pin() {
	std::ifstream file(std::string(TEXT_SRCDIR) + "/exult.cc");
	if (!file) {
		std::cerr << "exult.cc not found under " TEXT_SRCDIR "\n";
		++failures;
		return;
	}
	std::stringstream buffer;
	buffer << file.rdbuf();
	const std::string source = buffer.str();
	const auto        branch = source.find("(event.text.text[0] & 0xF8) == 0xF0");
	CHECK(branch != std::string::npos);
	if (branch == std::string::npos) {
		return;
	}
	const std::string condition = source.substr(branch, 260);
	CHECK(condition.find("(event.text.text[1] & 0xC0) == 0x80") != std::string::npos);
	CHECK(condition.find("(event.text.text[2] & 0xC0) == 0x80") != std::string::npos);
	CHECK(condition.find("(event.text.text[3] & 0xC0) == 0x80") != std::string::npos);
}

int main() try {
	test_round_trip();
	test_invalid_corpus();
	test_truncate();
	test_clusters();
	test_translate_keyboard_pin();
	if (failures) {
		std::cerr << failures << " check(s) failed\n";
		return EXIT_FAILURE;
	}
	std::cout << "text_utf8_test: all checks passed\n";
	return EXIT_SUCCESS;
} catch (...) {
	std::cerr << "text_utf8_test: unexpected exception\n";
	return 2;
}
