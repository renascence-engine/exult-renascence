/*
 *  relit_terrain.h - The land as the Relit renderer sees it: flat (phase 1 stub)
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
#ifndef RELIT_TERRAIN_H
#define RELIT_TERRAIN_H

class Game_object;

/*
 *  Britannia Relit raises the land into hills (terrain.h in f2fdb21). That is phase 6 of the port; until then the
 *  land is flat: every height is 0, nothing is raised, nothing needs sorting again. The names are the reference's,
 *  so the code adopted from it reads the same and the real terrain can replace this header.
 */
class Terrain {
public:
	static Terrain& get() {
		static Terrain instance;
		return instance;
	}

	bool active() const {
		return false;
	}

	bool raised() const {
		return false;
	}

	void sync() {}

	float at_px(float, float) const {
		return 0;
	}

	float lowest_px(float, float, float, float) const {
		return 0;
	}

	int under_object(const Game_object*) const {
		return 0;
	}

	bool needs_sort(int, int) const {
		return false;
	}

	void fill(int, int, int, int, unsigned char*, int, unsigned char*) const {}
};

#endif
