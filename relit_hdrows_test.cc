/*
 *  relit_hdrows_test.cc - Tests for the hd_lights.txt rows added in the sync to Britannia Relit v0.3.2
 *  (shut_frames, patch, snowcap and the frame-qualified 'material <shape>:<frame> void' rows), without a game loaded.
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
#include "relit/hdlights.h"

#include <cstdlib>
#include <fstream>
#include <iostream>
#include <set>
#include <sstream>
#include <string>
#include <utility>
#include <vector>
static int failures = 0;
#define CHECK(cond)                                                                       \
	do {                                                                                  \
		if (!(cond)) {                                                                    \
			std::cerr << __FILE__ << ':' << __LINE__ << ": CHECK failed: " #cond << '\n'; \
			++failures;                                                                   \
		}                                                                                 \
	} while (0)
using Pairs = std::vector<std::pair<int, int>>;

// The rows of one section of data/hd_lights.txt, as the loader reads them: a comment is '#' at the start or before a space.
static std::vector<std::vector<std::string>> rows_of(const std::string& text, const std::string& section) {
	std::istringstream                    in(text);
	std::vector<std::vector<std::string>> rows;
	std::string                           line;
	bool                                  ours = false;
	while (std::getline(in, line)) {
		for (size_t i = 0; i < line.size(); i++) {
			if (line[i] == '#'
				&& (line.find_first_not_of(" \t") == i || i + 1 == line.size() || line[i + 1] == ' ' || line[i + 1] == '\t')) {
				line = line.substr(0, i);
				break;
			}
		}
		std::istringstream       ls(line);
		std::vector<std::string> words;
		std::string              w;
		while (ls >> w) {
			words.push_back(w);
		}
		if (words.empty()) {
			continue;
		}
		if (words[0][0] == '[') {
			ours = words[0] == section;
			continue;
		}
		if (ours) {
			rows.push_back(words);
		}
	}
	return rows;
}

int main() {
	// The frame lists: parse and look up.
	{
		Pairs out;
		CHECK(Hd_rows::parse_frames(290, "0,1,2,3", out));
		CHECK(out.size() == 4 && out[0] == std::make_pair(290, 0) && out[3] == std::make_pair(290, 3));
		CHECK(Hd_rows::frame_listed(out, 290, 3));
		CHECK(!Hd_rows::frame_listed(out, 290, 4));
		CHECK(Hd_rows::frame_listed(out, 290, 3 | 32));    // The rotation bit is ignored.
		CHECK(!Hd_rows::frame_listed(out, 291, 0));        // Another shape is unaffected.
		CHECK(!Hd_rows::frame_listed(out, -1, 0) && !Hd_rows::frame_listed(out, 100000, 0));
		CHECK(Hd_rows::parse_frames(291, "7", out) && out.size() == 5 && Hd_rows::frame_listed(out, 291, 7));
		// A bad list adds nothing.
		const size_t before = out.size();
		CHECK(!Hd_rows::parse_frames(5, "1,x", out));
		CHECK(!Hd_rows::parse_frames(5, "1,,2", out));
		CHECK(!Hd_rows::parse_frames(5, "1,", out));
		CHECK(!Hd_rows::parse_frames(5, "", out));
		CHECK(!Hd_rows::parse_frames(5, "-1", out));
		CHECK(out.size() == before);
	}
	// The rows in data/hd_lights.txt.
	const char*       srcdir = std::getenv("srcdir");
	const std::string path   = std::string(srcdir && *srcdir ? srcdir : ".") + "/data/hd_lights.txt";
	std::ifstream     file(path);
	CHECK(bool(file));
	std::stringstream text;
	text << file.rdbuf();
	const auto si = rows_of(text.str(), "[si]");
	const auto bg = rows_of(text.str(), "[bg]");
	CHECK(!si.empty() && !bg.empty());
	Pairs                         si_shut, si_day;
	std::set<std::pair<int, int>> si_void;
	std::set<int>                 si_patch, si_snowcap;
	bool si_shut_shapes = false;    // A 'shut' row (all frames) naming a shutter: it would shut the open frames too.
	for (const auto& r : si) {
		if (r[0] == "shut_frames" && r.size() == 3) {
			CHECK(Hd_rows::parse_frames(std::stoi(r[1]), r[2], si_shut));
		} else if (r[0] == "daylight_frames" && r.size() == 3) {
			CHECK(Hd_rows::parse_frames(std::stoi(r[1]), r[2], si_day));
		} else if (r[0] == "material" && r.size() == 3 && r[2] == "void") {
			const size_t colon = r[1].find(':');
			si_void.emplace(std::stoi(r[1].substr(0, colon)), colon == std::string::npos ? -1 : std::stoi(r[1].substr(colon + 1)));
		} else if (r[0] == "patch") {
			for (size_t i = 1; i < r.size(); i++) {
				si_patch.insert(std::stoi(r[i]));    // (A "316:5" frame row gives its shape.)
			}
		} else if (r[0] == "snowcap") {
			for (size_t i = 1; i < r.size(); i++) {
				si_snowcap.insert(std::stoi(r[i]));
			}
		} else if (r[0] == "shut") {
			for (size_t i = 1; i < r.size(); i++) {
				si_shut_shapes = si_shut_shapes || r[i] == "290" || r[i] == "291";
			}
		}
	}
	// Shutters (#10): closed frames 0-3 let 30% in, all eight frames let daylight in, and no row shuts them all.
	for (const int shape : {290, 291}) {
		for (int frame = 0; frame < 8; frame++) {
			CHECK(Hd_rows::frame_listed(si_shut, shape, frame) == (frame < 4));
			CHECK(Hd_rows::frame_listed(si_day, shape, frame));
		}
	}
	CHECK(!si_shut_shapes);
	CHECK(!Hd_rows::frame_listed(si_shut, 954, 0));
	// The star field around the planets in a crystal ball (#18): frames 16-19 and 28-31 of shape 63, as void.
	std::set<std::pair<int, int>> want_void = {
			{48, -1}
    };
	for (const int frame : {16, 17, 18, 19, 28, 29, 30, 31}) {
		want_void.emplace(63, frame);
	}
	CHECK(si_void == want_void);
	// Flat pieces of cave ground (#14) and snow caps (#20).
	for (const int shape : {194, 840, 843, 844}) {
		CHECK(si_patch.count(shape) == 1);
	}
	CHECK(!si_snowcap.empty());
	// Black Gate has none of these: no frame-qualified void, no cave patch, its shutters keep their 'shut' row.
	bool bg_shut_all = false;
	for (const auto& r : bg) {
		CHECK(r[0] != "shut_frames");
		CHECK(!(r[0] == "material" && r.size() == 3 && r[2] == "void" && r[1].find(':') != std::string::npos));
		if (r[0] == "shut") {
			bg_shut_all = true;
		}
		if (r[0] == "patch") {
			for (size_t i = 1; i < r.size(); i++) {
				CHECK(r[i] != "194" && r[i] != "840");
			}
		}
	}
	CHECK(bg_shut_all);
	// Stone floors (v0.3.2 keys them on shapes 21, 1014 and 1016 in both games): one 'flagstone' row each, polished too.
	for (const auto* rows : {&si, &bg}) {
		std::set<int> stones, polished;
		for (const auto& r : *rows) {
			if (r[0] == "flagstone") {
				for (size_t i = 1; i < r.size(); i++) {
					stones.insert(std::stoi(r[i]));
				}
			} else if (r[0] == "material" && r.size() == 3 && r[2] == "polished") {
				polished.insert(std::stoi(r[1]));
			}
		}
		CHECK(stones == std::set<int>({21, 1014, 1016}));
		CHECK(polished.count(1014) == 1 && polished.count(1016) == 1);
	}
	if (failures != 0) {
		std::cerr << failures << " failure(s)\n";
		return 1;
	}
	std::cout << "relit_hdrows_test: ok\n";
	return 0;
}
