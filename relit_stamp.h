/*
 *  relit_stamp.h - What painting records in the Relit G-buffer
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
#ifndef RELIT_STAMP_H
#define RELIT_STAMP_H

#include "relit/gbuffer.h"

#include <SDL3/SDL_stdinc.h>

class Barge_object;
class Game_object;
struct Hd_light;

/*
 *  What painting an object records in the lighting G-buffer: its 3D box, given the screen location of its hot spot
 *  (adopted from Britannia Relit f2fdb21 gamerend.cc, with the per-game numbers in relit_data.h).
 *  'on_land': lit as standing on the land there (terrain.h); the land is flat until phase 6.
 */
Gbuf_stamp Object_stamp(const Game_object* obj, int x, int y, bool on_land = true);
// How bright a light an object gives, on the game's scale (candle 1, torch 5), from hd_lights.txt or else the game's own
// data.  0 if none.
int Light_brightness(const Game_object* obj, const Hd_light** kind = nullptr);
// The lifts a mountain's slope fills on a tile (absolute), a bit each, or 0.
uint16 Slope_at(int tx, int ty, Uint64 now);
// A flying carpet aloft (the barge being steered, up off the ground), or none.
const Barge_object* Carpet_aloft();
// How high the land is under a box (world units); 0 while the land is flat.
int Ground_under(const Gbuf_stamp& s, bool middle);

#endif
