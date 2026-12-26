/*
 *  relit_relief_test.cc - The 'relief' rows of data/hd_lights.txt give, for every game, family, shape and frame, the
 *  answer Britannia Relit v0.3.2 gives (tools/sir/relit-sync/relief-dump-v032.txt), and the row parser refuses
 *  what it should.  No game is loaded and no upstream clone is needed.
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
#ifdef HAVE_CONFIG_H
#	include <config.h>
#endif
#include "relit/relief/table.h"

#include <cstdlib>
#include <fstream>
#include <iostream>
#include <map>
#include <set>
#include <sstream>
#include <string>
#include <vector>
static int failures = 0;
#define CHECK(cond)                                                                       \
	do {                                                                                  \
		if (!(cond)) {                                                                    \
			std::cerr << __FILE__ << ':' << __LINE__ << ": CHECK failed: " #cond << '\n'; \
			++failures;                                                                   \
		}                                                                                 \
	} while (0)
using relit::Relief_family;
using relit::Relief_table;

static std::string Srcdir() {
	const char* srcdir = std::getenv("srcdir");
	return srcdir && *srcdir ? srcdir : ".";
}

// The 'relief' rows of one section of data/hd_lights.txt (the words after 'relief'), read as the loader reads them.
static std::vector<std::vector<std::string>> Rows_of(const std::string& section) {
	std::ifstream in(Srcdir() + "/data/hd_lights.txt");
	CHECK(bool(in));
	std::vector<std::vector<std::string>> rows;
	bool                                  ours = false;
	std::string                           line;
	while (std::getline(in, line)) {
		std::istringstream       ls(line.substr(0, line.find('#')));
		std::vector<std::string> words;
		for (std::string w; ls >> w;) {
			words.push_back(w);
		}
		if (words.empty()) {
			continue;
		}
		if (words[0][0] == '[') {
			ours = words[0] == section;
		} else if (ours && words[0] == "relief") {
			words.erase(words.begin());
			rows.push_back(words);
		}
	}
	return rows;
}

// What the oracle's value names stand for, found without the table's own lookup.
static int Value_of(const std::string& family, const std::string& name) {
	if (family == "decal" || family == "spectral" || family == "plank") {
		return name == "yes" ? 1 : -2;
	}
	if (family == "floor") {
		for (const auto& n : relit::relief_floor_names) {
			if (name == n.name) {
				return n.value;
			}
		}
		return -2;
	}
	if (family == "roof") {
		for (int i = 0; i < int(sizeof(relit::relief_roof_names) / sizeof(relit::relief_roof_names[0])); i++) {
			if (name == relit::relief_roof_names[i]) {
				return i;
			}
		}
		return -2;
	}
	if (family == "sign") {
		for (int i = 0; i < int(sizeof(relit::relief_sign_names) / sizeof(relit::relief_sign_names[0])); i++) {
			if (name == relit::relief_sign_names[i]) {
				return i;
			}
		}
		return -2;
	}
	for (int i = 0; i < relit::relief_name_count; i++) {
		if (name == relit::relief_names[i]) {
			return i;
		}
	}
	return -2;
}

int main() {
	// The oracle: (family, game) -> shape -> 256 values (-1 = no row).
	using Column = std::vector<int>;
	std::map<std::pair<std::string, std::string>, std::map<int, Column>> oracle;
	{
		std::ifstream in(Srcdir() + "/tools/sir/relit-sync/relief-dump-v032.txt");
		CHECK(bool(in));
		std::string line;
		int         lines = 0;
		while (std::getline(in, line)) {
			if (line.empty() || line[0] == '#') {
				continue;
			}
			std::istringstream ls(line);
			std::string        family, game, value, mask;
			int                shape = -1;
			CHECK(bool(ls >> family >> game >> shape >> value >> mask) && mask.size() == 64);
			const int v = Value_of(family, value);
			CHECK(v >= -1);
			auto& column = oracle[{family, game}][shape];
			column.resize(256, -1);
			for (int digit = 0; digit < 64 && digit < int(mask.size()); digit++) {
				const int d = std::stoi(mask.substr(digit, 1), nullptr, 16);
				for (int bit = 0; bit < 4; bit++) {
					if (d >> bit & 1) {
						CHECK(column[4 * digit + bit] == -1);    // Each frame has one value.
						column[4 * digit + bit] = v;
					}
				}
			}
			lines++;
		}
		CHECK(lines > 800);
	}

	// Every family, game, shape and frame: the rows say what the oracle says.
	const struct {
		const char*   name;
		Relief_family family;
	} families[] = {
			{  "ground",   Relief_family::Ground},
            {    "late",     Relief_family::Late},
            { "vehicle",  Relief_family::Vehicle},
			{ "fixture",  Relief_family::Fixture},
            {"building", Relief_family::Building},
            {   "decal",    Relief_family::Decal},
			{"spectral", Relief_family::Spectral},
            {   "plank",    Relief_family::Plank},
            {   "floor",    Relief_family::Floor},
			{    "roof",     Relief_family::Roof},
            {    "sign",     Relief_family::Sign}
    };

	CHECK(int(sizeof(families) / sizeof(families[0])) == int(Relief_family::Count));
	constexpr int shape_count = 1500;    // The dump covers shapes 0 to 1499.
	for (const char* game : {"bg", "si"}) {
		Relief_table table;
		const auto   rows = Rows_of(std::string("[") + game + "]");
		CHECK(rows.size() > 100);
		for (const auto& row : rows) {
			CHECK(table.add_row(row));
		}
		CHECK(table.row_count() == int(rows.size()));
		for (const auto& f : families) {
			const auto                         found = oracle.find({f.name, game});
			static const std::map<int, Column> none;
			const auto&                        shapes = found == oracle.end() ? none : found->second;
			for (int shape = 0; shape < shape_count; shape++) {
				const auto it = shapes.find(shape);
				for (int frame = 0; frame < 256; frame++) {
					const int want = it == shapes.end() ? -1 : it->second[frame];
					const int got  = table.value(f.family, shape, frame);
					if (got != want) {
						std::cerr << game << ' ' << f.name << " shape " << shape << " frame " << frame << ": rows give " << got
								  << ", the oracle " << want << '\n';
						failures++;
						break;    // One report per shape.
					}
				}
			}
		}
	}
	// The row parser: what it takes, and what it leaves alone when a row is wrong.
	{
		Relief_table t;
		CHECK(t.add_row({"ground", "Altar", "898", "*"}));
		CHECK(t.relief(Relief_family::Ground, 898, 0) == relit::Relief::Altar
			  && t.relief(Relief_family::Ground, 898, 255) == relit::Relief::Altar);
		CHECK(t.relief(Relief_family::Ground, 897, 0) == relit::Relief::None && t.value(Relief_family::Ground, 897, 0) == -1);
		CHECK(t.add_row({"ground", "Arm", "897,899-900", "0-1/32"}));
		CHECK(t.relief(Relief_family::Ground, 897, 33) == relit::Relief::Arm
			  && t.relief(Relief_family::Ground, 900, 225) == relit::Relief::Arm);
		CHECK(t.relief(Relief_family::Ground, 899, 2) == relit::Relief::None);     // Only frames 0 and 1.
		CHECK(t.relief(Relief_family::Ground, 898, 3) == relit::Relief::Altar);    // Another row's shape is untouched.
		CHECK(t.add_row({"ground", "Bag", "5", "7,9-10"}));
		CHECK(t.relief(Relief_family::Ground, 5, 9) == relit::Relief::Bag
			  && t.relief(Relief_family::Ground, 5, 8) == relit::Relief::None);
		CHECK(t.relief(Relief_family::Ground, 5, 9 + 32) == relit::Relief::None);    // No /32: this frame only.
		CHECK(t.add_row({"building", "None", "212", "*"}));
		CHECK(t.value(Relief_family::Building, 212, 0) == 0);    // Listed, without relief.
		CHECK(t.add_row({"decal", "yes", "209", "*"}) && t.flag(Relief_family::Decal, 209, 4)
			  && !t.flag(Relief_family::Decal, 210, 4));
		const int before = t.row_count();
		CHECK(!t.add_row({"ground", "Altar", "898"}));                 // Missing frames.
		CHECK(!t.add_row({"nothing", "Altar", "898", "*"}));           // Unknown family.
		CHECK(!t.add_row({"ground", "Nonsense", "898", "*"}));         // Unknown value.
		CHECK(!t.add_row({"decal", "no", "898", "*"}));                // A flag is 'yes'.
		CHECK(!t.add_row({"ground", "Altar", "x", "*"}));              // Not a number.
		CHECK(!t.add_row({"ground", "Altar", "898-897", "*"}));        // Backwards range.
		CHECK(!t.add_row({"ground", "Altar", "99999", "*"}));          // Past the largest shape.
		CHECK(!t.add_row({"ground", "Altar", "898", "256"}));          // Past the largest frame.
		CHECK(!t.add_row({"ground", "Altar", "898", "32/32"}));        // /32 takes frames 0-31.
		CHECK(!t.add_row({"ground", "Altar", "898", "1,,2"}));         // Empty item.
		CHECK(!t.add_row({"ground", "Altar", "898", "1,"}));           // Trailing comma.
		CHECK(!t.add_row({"ground", "Altar", "898", "", "extra"}));    // Too many words.
		CHECK(t.row_count() == before);
		// A refused row changes nothing.
		CHECK(t.relief(Relief_family::Ground, 898, 5) == relit::Relief::Altar && t.value(Relief_family::Ground, 99999, 0) == -1);
		t.clear();
		CHECK(t.row_count() == 0 && t.value(Relief_family::Ground, 898, 0) == -1);
	}
	if (failures != 0) {
		std::cerr << failures << " failure(s)\n";
		return 1;
	}
	std::cout << "relit_relief_test: ok\n";
	return 0;
}
