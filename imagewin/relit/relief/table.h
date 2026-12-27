/*
 *  table.h - Which shape and frame has which relief profile, from the 'relief' rows of hd_lights.txt.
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
 *
 *  Britannia Relit (v0.3.2, 735b384, GPL-2.0-or-later) keeps these answers in switches on shape numbers in its
 *  relief headers.  This tier keeps no shape number in C++ (engineering policy rule 3): the same answers are rows
 *  in hd_lights.txt, made from a dump of theirs by tools/sir/relit-sync/gen_relief_rows.py.
 *
 *      relief <family> <value> <shapes> <frames>
 *
 *  A pure class, with no game, SDL or window in it (rule 12), so a unit test can load the rows and compare them
 *  with the dump.
 */
#pragma once
#include "common_types.h"
#include "profiles.h"

#include <array>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <string>
#include <unordered_map>
#include <vector>

namespace relit {
	// What a row answers.  The families are the questions the relief code asks of a shape and frame.
	enum class Relief_family : uint8 {
		Ground,      // The profile of loose objects, in the order of profile_for.
		Late,        // The profiles profile_for tries after the body-shape rule.
		Vehicle,     // Pieces of ships and wagons.
		Fixture,     // Furniture that carries a light (value Fixture only).
		Building,    // Walls, doors, windows: the profile by shape. "None" is "listed, no relief".
		Decal,       // Dust and soot: colour only.
		Spectral,    // Ghosts made of palette transforms.
		Plank,       // Objects that are boarded floors.
		Floor,       // The floor finish tag of a flat tile (carpet, planks, cobbles, paving).
		Roof,        // The covering of a four-tile roof piece (Roof_lighting::Cover).
		Sign,        // The G-buffer profile of a shop sign, street board or post (Gbuf_stamp::Profile).
		Count
	};
	constexpr inline const char* relief_family_names[]
			= {"ground", "late", "vehicle", "fixture", "building", "decal", "spectral", "plank", "floor", "roof", "sign"};
	static_assert(sizeof(relief_family_names) / sizeof(relief_family_names[0]) == size_t(Relief_family::Count));

	// Values of the Floor family: the tag byte put on a flat's normals (paving.h has the enumerators).
	struct Relief_named_value {
		const char* name;
		int         value;
	};

	constexpr inline Relief_named_value relief_floor_names[] = {
			{   "cobble", 189},
            {   "carpet", 190},
            {    "plank", 191},
            {     "Slab", 192},
            {   "JointY", 193},
            {   "JointX", 194},
			{  "JointXY", 195},
            {"JointDown", 196},
            {  "JointUp", 197},
            {    "Block", 198},
            {  "RimDown", 199},
            {    "RimUp", 200},
			{    "CutNE", 201},
            {    "CutSE", 202},
            {    "CutNW", 203},
            {    "CutSW", 204}
    };
	// Values of the Roof family: the enumerators of Roof_lighting::Cover in order (rooflighting.h).
	constexpr inline const char* relief_roof_names[] = {"Plain", "Clay", "Slate", "Wood", "Thatch"};
	// Values of the Sign family: the enumerators of Gbuf_stamp::Profile in order (gbuffer.h).
	constexpr inline const char* relief_sign_names[] = {"Standard", "Crown", "Post", "Thin_post", "Board_east", "Board_south"};

	class Relief_table {
	public:
		constexpr static int absent    = -1;
		constexpr static int max_shape = 2047;

		void clear() {
			for (auto& f : by_shape) {
				f.clear();
			}
			rows = 0;
		}

		int row_count() const {
			return rows;
		}

		// The words of a row after 'relief': <family> <value> <shapes> <frames>.  False (nothing added) if it is malformed.
		bool add_row(const std::vector<std::string>& words) {
			if (words.size() != 4) {
				return false;
			}
			int family = -1;
			for (int i = 0; i < int(Relief_family::Count); i++) {
				if (words[0] == relief_family_names[i]) {
					family = i;
				}
			}
			const int             value = family < 0 ? -1 : value_of(Relief_family(family), words[1]);
			std::vector<int>      shapes;
			std::array<bool, 256> frames{};
			if (family < 0 || value < 0 || !parse_numbers(words[2], max_shape, shapes) || !parse_frames(words[3], frames)) {
				return false;
			}
			auto& table = by_shape[family];
			for (const int shape : shapes) {
				auto it = table.find(shape);
				if (it == table.end()) {
					it = table.emplace(shape, std::array<std::int16_t, 256>{}).first;
					it->second.fill(absent);
				}
				for (int f = 0; f < 256; f++) {
					if (frames[f]) {
						it->second[f] = std::int16_t(value);
					}
				}
			}
			rows++;
			return true;
		}

		// The value for a shape and frame (the rotation bits of the frame are part of it), or 'absent'.
		int value(Relief_family family, int shape, int frame) const {
			const auto& table = by_shape[int(family)];
			const auto  it    = table.find(shape);
			return it == table.end() ? absent : it->second[frame & 255];
		}

		// As a profile: None if there is no row.
		Relief relief(Relief_family family, int shape, int frame) const {
			const int v = value(family, shape, frame);
			return v < 0 ? Relief::None : Relief(v);
		}

		bool flag(Relief_family family, int shape, int frame) const {
			return value(family, shape, frame) > 0;
		}

	private:
		static int value_of(Relief_family family, const std::string& name) {
			switch (family) {
			case Relief_family::Decal:
			case Relief_family::Spectral:
			case Relief_family::Plank:
				return name == "yes" ? 1 : -1;
			case Relief_family::Floor:
				for (const auto& n : relief_floor_names) {
					if (name == n.name) {
						return n.value;
					}
				}
				return -1;
			case Relief_family::Roof:
				for (int i = 0; i < int(sizeof(relief_roof_names) / sizeof(relief_roof_names[0])); i++) {
					if (name == relief_roof_names[i]) {
						return i;
					}
				}
				return -1;
			case Relief_family::Sign:
				for (int i = 0; i < int(sizeof(relief_sign_names) / sizeof(relief_sign_names[0])); i++) {
					if (name == relief_sign_names[i]) {
						return i;
					}
				}
				return -1;
			default:
				for (int i = 0; i < relief_name_count; i++) {
					if (name == relief_names[i]) {
						return i;
					}
				}
				return -1;
			}
		}

		static bool parse_int(const std::string& s, int limit, int& out) {
			if (s.empty() || s.size() > 5 || s.find_first_not_of("0123456789") != std::string::npos) {
				return false;
			}
			out = std::atoi(s.c_str());
			return out <= limit;
		}

		// "150,155-157": numbers and inclusive ranges.
		static bool parse_numbers(const std::string& text, int limit, std::vector<int>& out) {
			size_t from = 0;
			while (from <= text.size()) {
				size_t to = text.find(',', from);
				if (to == std::string::npos) {
					to = text.size();
				}
				const std::string item = text.substr(from, to - from);
				const size_t      dash = item.find('-');
				int               a = 0, b = 0;
				if (dash == std::string::npos
							? !parse_int(item, limit, a)
							: !(parse_int(item.substr(0, dash), limit, a) && parse_int(item.substr(dash + 1), limit, b))) {
					return false;
				}
				if (dash == std::string::npos) {
					b = a;
				}
				if (b < a) {
					return false;
				}
				for (int i = a; i <= b; i++) {
					out.push_back(i);
				}
				from = to + 1;
			}
			return true;
		}

		// "*", "0-3,8", or either with "/32": every listed frame also with the rotation bits 32, 64 ... 224.
		static bool parse_frames(std::string text, std::array<bool, 256>& frames) {
			if (text == "*") {
				frames.fill(true);
				return true;
			}
			const bool rotated = text.size() > 3 && text.compare(text.size() - 3, 3, "/32") == 0;
			if (rotated) {
				text.resize(text.size() - 3);
			}
			std::vector<int> listed;
			if (!parse_numbers(text, rotated ? 31 : 255, listed)) {
				return false;
			}
			for (const int f : listed) {
				for (int k = 0; k < (rotated ? 8 : 1); k++) {
					frames[f + 32 * k] = true;
				}
			}
			return true;
		}

		std::array<std::unordered_map<int, std::array<std::int16_t, 256>>, size_t(Relief_family::Count)> by_shape;
		int                                                                                              rows = 0;
	};

	// The rows of the game that is loaded (Hd_object_table::load reads them).
	inline Relief_table& relief_rows() {
		static Relief_table table;
		return table;
	}
}    // namespace relit
