/*
 *  relit_data_game.cc - The current game's Relit numbers (the game side of relit_data.h)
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

#include "relit_data.h"

#include "game.h"
#include "utils.h"

#include <fstream>
#include <iostream>

namespace {
	Relit_data& table() {
		static Relit_data data;
		return data;
	}
	int loaded_game = -1;
}    // namespace

void Relit_data::reload() {
	loaded_game               = int(Game::get_game_type());
	const std::string path    = get_data_file_path("hd_lights.txt");
	std::ifstream     in(path);
	if (!in) {
		std::cerr << "Lighting: can't read '" << path << "'; using default numbers" << std::endl;
		table() = Relit_data();
		return;
	}
	table().load(in, Game::get_game_type() == SERPENT_ISLE ? "[si]" : "[bg]", std::cerr, path);
}

bool Relit_data::file_usable(std::string& why) {
	const std::string path = get_data_file_path("hd_lights.txt");
	std::ifstream     in(path);
	if (!in) {
		return true;    // (Missing: the reference's own defaults, as it does.)
	}
	if (!has_section(in)) {
		why = "'" + path + "' has no [bg] or [si] section";
		return false;
	}
	return true;
}

const Relit_data& Relit_data::get() {
	if (loaded_game != int(Game::get_game_type())) {
		reload();
	}
	return table();
}
