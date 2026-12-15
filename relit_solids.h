/*
 *  relit_solids.h - What is solid on each tile of a chunk, for the Relit lighting (relit_collect.cc)
 *
 *  Copyright (C) 2026  Britannia Relit (adopted from f2fdb21 gamerend.cc, GPL-2.0-or-later)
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
#ifndef RELIT_SOLIDS_H
#define RELIT_SOLIDS_H

#include "common_types.h"
#include "exult_constants.h"
#include "relit/lightrender.h"

#include <array>
#include <map>

class Game_map;

/*
 *  What's solid on each tile of a chunk, for shadows cast from off the screen, as the lighting sees things on the
 *  screen: a bit per lift (0-15).  Made again when a few seconds old, or when other roofs are hidden.
 */
struct Chunk_solids {
	std::array<Light_frame::Woodland, c_tiles_per_chunk * c_tiles_per_chunk> woodland{};
	std::array<uint16, c_tiles_per_chunk * c_tiles_per_chunk>                lifts{};
	std::array<uint16, c_tiles_per_chunk * c_tiles_per_chunk>                hard{};    // (Lifts with more than leaves.)
	uint64                                                                   made      = 0;
	int                                                                      skip_lift = -1;
};

extern std::map<int, Chunk_solids> chunk_solids;
const Chunk_solids&                Solids_of(Game_map* map, int cx, int cy, uint64 now, int skip_lift);

#endif
