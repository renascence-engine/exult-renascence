/*
 *  gpuworld_test.cc - Tests of gpuworld_core (no SDL, no GPU).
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
 */
#ifdef HAVE_CONFIG_H
#	include <config.h>
#endif
#include "gpuworld_core.h"
#include "gpuworld_layout.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <exception>
#include <string>
#include <vector>

// The tests index the uniform blocks with small constants (BLOCK * 4 + lane); no product can overflow an int.
// NOLINTBEGIN(bugprone-implicit-widening-of-multiplication-result)
namespace {
	int failures = 0;

	void Check(bool ok, const char* what) {
		if (!ok) {
			std::printf("FAIL: %s\n", what);
			failures++;
		}
	}

	void Check(bool ok, const std::string& what) {
		Check(ok, what.c_str());
	}

	using namespace Gpu_world_core;

	void Planes() {
		uint8_t s[4], n[4];
		Make_pixel(Rec_none, 100, 7, 9, s, n);
		Check(s[2] == Unlit, "no face is unlit");
		Make_pixel(Rec_ground, 0, 128, 128, s, n);
		Check(s[2] == (Face_top | Ground) && s[0] == 0, "ground flag, z 0");
		Make_pixel(Rec_south, 64, 1, 2, s, n);
		Check(s[2] == Face_south && s[0] == 16, "south face, height 64/16ths = 16 world units");
		Check(n[0] == 1 && n[1] == 2 && n[2] == 0, "normal copied");
		Make_pixel(Rec_east, 0, 0, 0, s, n);
		Check(s[2] == Face_east, "east face");
		Make_pixel(Rec_rounded, 0, 0, 0, s, n);
		Check(s[2] == Face_top && s[3] == Organic, "rounded is organic");
		Make_pixel(Rec_top, 65535, 0, 0, s, n);
		Check(s[0] == 255 && s[1] == 0, "z clamps to 255, entry 0");
		// The recorder's other bits above the face mask are ignored.
		Make_pixel(static_cast<uint8_t>(0x80 | Rec_east), 0, 0, 0, s, n);
		Check(s[2] == Face_east, "face mask");
		const uint8_t  facing[3] = {Rec_ground, Rec_south, Rec_none};
		const uint16_t height[3] = {0, 8, 0};
		const uint8_t  nxy[6]    = {128, 128, 5, 6, 128, 128};
		uint8_t        so[12], no[12];
		Make_row(3, facing, height, nxy, so, no);
		Check(so[4 + 0] == 2 && so[4 + 2] == Face_south && no[4] == 5 && no[5] == 6 && so[8 + 2] == Unlit, "row");
	}

	void Overhang() {
		uint8_t s[4], n[4];
		// A south face 40 world units high (height 160) whose object starts at 20 (entry 80): a gap under an eave.
		Pixel_info eave;
		eave.entry = 80;
		Make_pixel(Rec_south, 160, 128, 128, s, n, &eave);
		Check(s[0] == 40 && s[1] == 20, "entry height recorded");
		Check(!Solid_in(s, 10.0f), "overhang: a shadow ray at height 10 passes under the eave");
		Check(Solid_in(s, 30.0f), "overhang: a ray at height 30 meets the eave");
		Check(!Solid_in(s, 45.0f), "above the top is open");
		// Without the entry height (the spike) the face is solid down to the ground.
		Make_pixel(Rec_south, 160, 128, 128, s, n);
		Check(s[1] == 0 && Solid_in(s, 10.0f), "entry 0: the ray is blocked low down");
		// A roof slab on walls: a top held up off the ground is solid only through its thickness.
		Pixel_info roof;
		roof.entry  = 80;
		roof.raised = true;
		Make_pixel(Rec_top, 160, 128, 128, s, n, &roof);
		Check((s[3] & material_raised) != 0 && !Solid_in(s, 10.0f) && Solid_in(s, 39.0f),
			  "raised top: open under, solid at the top");
		Make_pixel(Rec_top, 160, 128, 128, s, n);
		Check(Solid_in(s, 10.0f), "a plain top is solid all the way down");
		// A ray from the ground at the lamp's side to a light beyond: walk it under the eave and over a plain wall.
		Make_pixel(Rec_south, 160, 128, 128, s, n, &eave);
		bool blocked = false;
		for (int z = 2; z < 18; z += 2) {
			blocked = blocked || Solid_in(s, float(z));
		}
		Check(!blocked, "a low ray crossing the eave's pixel is never blocked");
		// Ground never has an entry height, and the entry cannot exceed the front.
		Pixel_info high;
		high.entry = 4000;
		Make_pixel(Rec_ground, 0, 128, 128, s, n, &high);
		Check(s[1] == 0, "ground enters at 0");
		Make_pixel(Rec_south, 40, 128, 128, s, n, &high);
		Check(s[1] <= s[0], "entry stays under the front");
	}

	void Materials() {
		using M = Environment_core::Material;
		Check(Relit_material(M::unknown) == Material_default, "unknown: from the face");
		Check(Relit_material(M::roof) == Roof && Relit_material(M::grass) == Grass && Relit_material(M::water) == Water, "classes");
		Check(Relit_material(M::mud) == Sand && Relit_material(M::sand) == Sand, "mud and sand");
		Check(Relit_material(M::leaves) == Organic && Relit_material(M::person) == Person, "leaves and people");
		Check(Relit_material(M::stone) == Solid && Relit_material(M::metal) == Solid, "stone and metal are solid");
		for (int c = 0; c < static_cast<int>(M::count); c++) {
			const uint8_t code = Relit_material(static_cast<M>(c));
			Check(code == Material_default || code < 14, "every class maps to a code the shader knows");
		}
		uint8_t    s[4], n[4];
		Pixel_info grass;
		grass.material = Grass;
		Make_pixel(Rec_ground, 0, 128, 128, s, n, &grass);
		Check(s[3] == Grass && s[2] == (Face_top | Ground), "ground classed as grass");
		Make_pixel(Rec_rounded, 8, 0, 0, s, n, nullptr);
		Check(s[3] == Organic, "no class: the face decides");
		grass.material = Roof;
		Make_pixel(Rec_rounded, 8, 0, 0, s, n, &grass);
		Check(s[3] == Roof, "a class beats the face");
		// A row with info.
		const uint8_t  facing[2] = {Rec_south, Rec_ground};
		const uint16_t height[2] = {160, 0};
		const uint8_t  nxy[4]    = {128, 128, 128, 128};
		Pixel_info     info[2];
		info[0].entry = 80;
		uint8_t so[8], no[8];
		Make_row(2, facing, height, nxy, so, no, info);
		Check(so[1] == 20 && so[5] == 0, "row with info");
	}

	void Look_file() {
		Look        look;
		std::string error;
		const Look  defaults;
		Check(Parse_look("", look, &error) && look.sky[0] == defaults.sky[0], "empty file: defaults");
		Check(Parse_look(
					  "# a comment\nsky 0.1 0.2 0.3  # trailing\nsun_gain 3\ngrade_dark 1 1 1 1\nsky 0.4 0.5 0.6\n", look, &error),
			  "good file parses");
		Check(look.sky[0] == 0.4f && look.sky[2] == 0.6f, "later rows win");
		Check(look.sun_gain == 3.0f && look.grade_dark[3] == 1.0f && look.sky_night[0] == defaults.sky_night[0],
			  "others keep defaults");
		const char* bad[] = {"sky 1 2\n",     "sky 1 2 3 4\n",  "sky a b c\n",         "wobble 1 2 3\n",
							 "sun_gain\n",    "sun_gain -1\n",  "grade_light 1 1 1\n", "sky 1 2 3\nsky 99 0 0\n",
							 "sky nan 1 1\n", "sky 1e400 1 1\n"};
		for (const char* text : bad) {
			look        = Look();
			look.sky[0] = 0.9f;
			error.clear();
			const bool ok = Parse_look(text, look, &error);
			Check(!ok && !error.empty() && look.sky[0] == defaults.sky[0] && error.find("line") != std::string::npos,
				  (std::string("bad look rejected: ") + text).c_str());
		}
		// Binary rubbish and a missing final newline never crash.
		const std::string junk(300, '\xff');
		Check(!Parse_look(junk, look, nullptr), "junk rejected");
		Check(Parse_look("fog 0.5 0.5 0.5", look, nullptr) && look.fog[0] == 0.5f, "no final newline");
	}

	void Lights() {
		std::vector<Light> v;
		for (int i = 0; i < 70; i++) {
			Light l;
			l.radius    = 10;
			l.intensity = static_cast<float>(i + 1);
			v.push_back(l);
		}
		Light big;
		big.radius    = 100;
		big.intensity = 10;    // 100000 beats 70 * 100.
		v.push_back(big);
		Select_lights(v);
		Check(v.size() == 64, "at most 64 lights");
		Check(v[0].radius == 100, "strongest first");
		Check(v[1].intensity == 70 && v[63].intensity == 8, "then by intensity, weakest dropped");
		std::vector<Light> few(3);
		Select_lights(few);
		Check(few.size() == 3, "few lights are all kept");
		Check(Occlusion_passes(0) == 1 && Occlusion_passes(2) == 1 && Occlusion_passes(3) == 2 && Occlusion_passes(6) == 2
					  && Occlusion_passes(7) == 3 && Occlusion_passes(10) == 3 && Occlusion_passes(11) == 4
					  && Occlusion_passes(64) == 4,
			  "occlusion passes");
		Check(First_light(0) == 0 && First_light(1) == 2 && First_light(2) == 6 && First_light(3) == 10, "first light");
		Frame_blocks b;
		Light        a;
		a.x = 10, a.y = 20, a.z = 4, a.radius = 30, a.r = 1, a.g = 0.5f, a.b = 0.25f, a.intensity = 2;
		Fill_lights({a}, b);
		Check(b.lights[0] == 14 && b.lights[1] == 24 && b.lights[2] == 4 && b.lights[3] == 30, "light position and radius");
		Check(b.lights[4] == 2 && b.lights[5] == 1 && b.lights[6] == 0.5f && b.lights[7] == 0, "light colour x intensity");
		Set_pass(b, 6);
		Check(b.at(Layout_Frame::pass)[0] == 6, "pass first light");
	}

	void Look_planes() {
		uint8_t s[4], n[4];
		// All 14 materials and the flag bits are written as given.
		for (int m = 0; m < 14; m++) {
			Pixel_info info;
			info.material = static_cast<uint8_t>(m);
			Make_pixel(Rec_south, 8, 128, 128, s, n, &info);
			Check(s[3] == m, "material code written");
		}
		Pixel_info flagged;
		flagged.material = Stone;
		flagged.flags    = material_dusted | material_laden | material_coastal | material_raised;    // Raised is not data's.
		Make_pixel(Rec_top, 8, 128, 128, s, n, &flagged);
		Check(s[3] == (Stone | material_dusted | material_laden | material_coastal), "dusted, laden and coastal bits");
		flagged.raised = true;
		Make_pixel(Rec_top, 8, 128, 128, s, n, &flagged);
		Check((s[3] & material_raised) != 0 && (s[3] & material_mask) == Stone, "raised bit from the recorder");
		// The glow in the normal plane, and zero without a row.
		Pixel_info lamp;
		lamp.glow = 32, lamp.glow_kind = 16 + 120;
		Make_pixel(Rec_south, 8, 5, 6, s, n, &lamp);
		Check(n[0] == 5 && n[1] == 6 && n[2] == 32 && n[3] == 136, "glow and kind in the normal plane");
		Make_pixel(Rec_south, 8, 5, 6, s, n);
		Check(n[2] == 0 && n[3] == 0, "no row: no glow");
		// An object with no row is byte for byte what it was (the recorder's face decides the material).
		Pixel_info plain;
		uint8_t    s2[4], n2[4];
		Make_pixel(Rec_rounded, 8, 5, 6, s, n, &plain);
		Make_pixel(Rec_rounded, 8, 5, 6, s2, n2);
		Check(std::equal(s, s + 4, s2) && std::equal(n, n + 4, n2), "no row: the same bytes as no info");
	}
	void Hd_lights() {
		Shape_look  look;
		std::string error;
		const char* good = "# header\n[bg]\nmaterial 181 forest\nmaterial 7:3 water  # one frame\nlight 338 * 4 #ffb868 0.5 0.9\n"
						   "light 526 * - #ffc474 0.0 0.85\nlight 825 0 0 #ff8030 0.0 1.0\nmagic 547 #6fb4ff 2\nmagic 707 own 3 portal\n"
						   "gold 100 101\nsolid_shade 200 1,2\ndragon 300\ndusted 314 323\nladen 306\nsurf 400\nrounded tree bush\n"
						   "stony rock\nroof roof\nsprite 2 0\nwindow 5 *\nriver 1 2 3 4 5\nsway 526\n[si]\nmaterial 181 sand\n";
		Check(Parse_shape_look(good, "bg", look, &error), ("a good hd_lights.txt parses: " + error).c_str());
		Check(look.Find(181, 0).material == Forest, "bg section: material forest");
		Check(look.Find(7, 3).material == Water && look.Find(7, 2).material == -1, "material for one frame only");
		Check(look.Find(338, 4).light == 4, "light brightness");
		Check(look.Find(526, 0).light == -1, "light brightness - : the game's own");
		Check(look.Find(825, 0).light == 0 && look.Find(825, 1).light == -1, "light 0 turns a frame's glow off");
		Check(look.Find(547, 0).kind == 16 + 163 || look.Find(547, 0).kind > 16, "magic aura by hue");
		Check(look.Find(547, 0).glow == 30, "magic strength 2: glow 30");
		Check(look.Find(707, 0).kind == 3 && look.Find(707, 0).glow == 40, "magic portal strength 3");
		Check(look.Find(100, 0).weak_kind == 11 && look.Find(101, 7).weak_kind == 11, "gold");
		Check(look.Find(200, 1).weak_kind == 12 && look.Find(200, 2).weak_kind == 12 && look.Find(200, 0).weak_kind == -1, "solid_shade frames");
		Check(look.Find(300, 0).kind == 9 && look.Find(300, 0).glow == 32, "dragon");
		Check((look.Find(314, 0).flags & material_dusted) != 0 && (look.Find(323, 5).flags & material_dusted) != 0, "dusted");
		Check((look.Find(306, 0).flags & material_laden) != 0 && (look.Find(400, 0).flags & material_coastal) != 0, "laden, surf");
		Check(look.rounded.size() == 2 && look.stony.size() == 1 && look.roof.size() == 1, "name words kept");
		Check(look.Find(2, 0).material == -1 && look.Find(5, 0).material == -1, "other row kinds read past");
		// The other game's section is not read; the first game's rows stay.
		Shape_look si;
		Check(Parse_shape_look(good, "si", si, &error) && si.Find(181, 0).material == Sand && si.Find(338, 4).light == -1,
			  "si section only");
		// Rows before any section are for every game, and later rows win.
		Shape_look both;
		Check(Parse_shape_look("material 5 sand\nmaterial 5 grass\nglow 9:2 20 1\n", "", both, &error)
					  && both.Find(5, 0).material == Grass && both.Find(9, 2).glow == 20 && both.Find(9, 2).kind == 1
					  && both.Find(9, 3).glow == -1,
			  "unsectioned rows, later rows win");
		// A frame row keeps what the shape's any-frame row says and adds its own.
		Shape_look merged;
		Check(Parse_shape_look("dusted 7\nmaterial 7:1 stone\n", "", merged, &error), "merge file");
		Check((merged.Find(7, 1).flags & material_dusted) != 0 && merged.Find(7, 1).material == Stone, "frame row on top of the shape's");
		// A bad row ignores the file and says which line.
		Shape_look bad;
		Check(!Parse_shape_look("material 1 solid\nmaterial x solid\n", "", bad, &error) && bad.empty()
					  && error.find("line 2") != std::string::npos,
			  "a bad row: file ignored, line named");
		for (const char* junk : {"material 1\n", "material 1 lava\n", "light 1 * 5\n", "magic 1 #12 2\n", "magic 1 own 9\n",
								 "magic 1 own 2 spooky\n", "glow 1 300 0\n", "gold x\n", "solid_shade 1 a,b\n"}) {
			Shape_look j;
			Check(!Parse_shape_look(junk, "", j, nullptr), "junk row rejected");
		}
		Check(Parse_shape_look("", "bg", look, nullptr) && look.empty(), "empty text: empty table");
		// Britannia Relit's glow of a light: min(24 + 3 b, 40).
		Check(Light_glow(0) == 0 && Light_glow(1) == 27 && Light_glow(5) == 39 && Light_glow(7) == 40, "light glow");
		// Resolving a row into a pixel's info.
		Pixel_info info;
		Shape_row  row;
		Apply_shape_row(row, 0, info);
		Check(info.material == Material_default && info.glow == 0 && info.glow_kind == 0, "no row, no light: nothing");
		Apply_shape_row(row, 5, info);
		Check(info.glow == 39 && info.glow_kind == 0, "a game light glows from its brightness");
		row.light = 0;
		Apply_shape_row(row, 5, info);
		Check(info.glow == 0, "a row's brightness 0 turns the glow off");
		Pixel_info gold;
		Shape_row  g;
		g.weak_kind = 11;
		Apply_shape_row(g, 0, gold);
		Check(gold.glow == 0 && gold.glow_kind == 11, "gold with no light: kind 11 only");
		Pixel_info gold_lamp;
		Apply_shape_row(g, 5, gold_lamp);
		Check(gold_lamp.glow == 39 && gold_lamp.glow_kind == 0, "gold that is a light: its light's glow, kind 0");
		// The bundled Black Gate rows (Britannia Relit's data) read without error, when the test runs next to them.
		for (const char* path : {"data/bg/hd_lights.txt", "../../data/bg/hd_lights.txt"}) {
			if (FILE* f = std::fopen(path, "rb")) {
				std::string text;
				char        buf[4096];
				size_t      got;
				while ((got = std::fread(buf, 1, sizeof buf, f)) > 0) {
					text.append(buf, got);
				}
				std::fclose(f);
				Shape_look bg;
				Check(Parse_shape_look(text, "bg", bg, &error), "the bundled bg hd_lights.txt parses");
				Check(bg.size() > 150 && bg.Find(181, 0).material == Forest, "the bundled bg file has its material and glow rows");
				break;
			}
		}
	}
	void Roof_map() {
		std::vector<uint8_t> out(2 * roof_map_size, 7);
		Make_roof_map(nullptr, 0, 0, 128, 10, out.data());
		Check(out[0] == 255 && out[1] == 255 && out[2] == 0 && out[3] == 0, "open sky: no roof, nothing solid");
		Check(out[roof_map_size] == 0 && out[2 * roof_map_size - 1] == 0, "the land under it is level");
		const uint8_t shelter[6] = {0, 255, 130, 127, 255, 0};    // 3 x 2 tiles.
		Make_roof_map(shelter, 3, 2, 128, 10, out.data());
		auto tile = [&](int x, int y) {
			return &out[(size_t(y) * roof_map_w + size_t(x)) * roof_map_bytes];
		};
		Check(tile(0, 0)[0] == 255 && tile(1, 0)[0] == 10 && tile(1, 0)[1] == 10, "a sheltered tile has a roof 10 lifts up");
		Check(tile(2, 0)[0] == 10 && tile(0, 1)[0] == 255 && tile(1, 1)[0] == 10 && tile(2, 1)[0] == 255, "threshold 128");
		Check(tile(1, 0)[2] == 0 && tile(1, 0)[3] == 0, "no solid things");
		Check(tile(3, 0)[0] == 255 && tile(0, 2)[0] == 255, "outside the shelter rectangle: open");
		// Hidden roofs (the Avatar inside) do not change the bytes: the shader reads the room kind bits of the second byte.
		Check((tile(1, 0)[1] >> 6) == 0, "room kind bits clear");
	}

	// Gate 1 (14 Dec): a lamp post 6 lifts tall, a wall north of it and a person south of it, recorded as the recorder
	// would (a box's top, south and east faces; an upright figure's front), on open ground.  The CPU twin of the
	// occlusion pass checks the pool fades with no hard ring, and that the wall and the person are lit.
	struct Lamp_scene {
		constexpr static int w = 160, h = 160;
		std::vector<uint8_t> surface = std::vector<uint8_t>(size_t(w) * h * 4), normals = std::vector<uint8_t>(size_t(w) * h * 4);

		void put(int sx, int sy, uint8_t face, int z, const Pixel_info* info = nullptr) {
			if (sx < 0 || sy < 0 || sx >= w || sy >= h) {
				return;
			}
			const size_t at = (size_t(sy) * w + sx) * 4;
			Make_pixel(face, uint16_t(z * 4), 128, 128, &surface[at], &normals[at], info);
		}

		// A box x0..x1, y0..y1 (world units), its base at z 0, its top at z top.
		void box(int x0, int x1, int y0, int y1, int top) {
			for (int y = y0; y < y1; y++) {
				for (int x = x0; x < x1; x++) {
					put(x - top, y - top, Rec_top, top);
				}
			}
			for (int z = 0; z < top; z++) {
				for (int x = x0; x < x1; x++) {
					put(x - z, y1 - z, Rec_south, z);
				}
				for (int y = y0; y < y1; y++) {
					put(x1 - z, y - z, Rec_east, z);
				}
			}
		}

		Lamp_scene(bool actor) {
			for (int y = 0; y < h; y++) {
				for (int x = 0; x < w; x++) {
					put(x, y, Rec_ground, 0);
				}
			}
			box(60, 100, 56, 64, 32);    // The wall.
			box(76, 84, 76, 84, 24);     // The lamp post.
			Pixel_info person;
			person.actor = actor;
			for (int z = 0; z < 20; z++) {    // Standing at y 92, facing the viewer.
				for (int dx = -2; dx <= 2; dx++) {
					put(80 + dx - z, 92 - z, Rec_rounded, z, &person);
				}
			}
		}

		// Light reaching texel (tx, ty), moved along n, from the lamp packed as Fill_lights does: falloff x visibility.
		float reach(int tx, int ty, const float n[3], bool own_box) const {
			Light l;
			l.x = 80 - 24, l.y = 80 - 24, l.z = 24;
			Relit_lamp(7, 1.0f, 0.77f, 0.5f, l);
			if (own_box) {    // As relit_show: half the box and a unit, z from under its base to over its top.
				l.half_x = l.half_y = 5, l.z_min = -1, l.z_max = 26;
			}
			Frame_blocks b;
			Fill_lights({l}, b, true);
			const float* v  = b.lights.data();
			const float  z0 = surface[(size_t(ty) * w + tx) * 4];
			const float  dx = v[0] - (tx + 0.5f + z0 + n[0]), dy = v[1] - (ty + 0.5f + z0 + n[1]), dz = v[2] - (z0 + n[2]);
			return Falloff(std::sqrt(dx * dx + dy * dy + dz * dz), v[3]) * Light_visibility(surface.data(), w, h, tx, ty, n, v);
		}
	};

	void Lamp_heights() {
		const float      up[3] = {0, 0, 1}, south[3] = {0, 1, 0};
		const Lamp_scene fixed(true), before(false);
		// The pool along a line south of the post: lit, and no step between neighbouring texels over 0.03 (the peak is
		// about 1.2), out to the edge of the scene.
		float worst = 0, first = fixed.reach(80, 100, up, true);
		for (int y = 101; y < Lamp_scene::h; y++) {
			worst = std::max(worst, std::abs(fixed.reach(80, y, up, true) - fixed.reach(80, y - 1, up, true)));
		}
		Check(first > 0.3f && worst <= 0.03f, "lamp pool: lit, no hard ring (largest step " + std::to_string(worst) + ")");
		// Without the light's own box (the gate 1 build) the post's art shades its own pool.
		Check(before.reach(80, 100, up, false) == 0.0f, "repro: without its own box the post shades its pool");
		// The person under the lamp (their front, half way up) and the wall's south face, towards the lamp.
		const float person = fixed.reach(80 - 10, 92 - 10, up, true), wall = fixed.reach(70 - 8, 64 - 8, south, true);
		Check(person > 0.3f, "person under the lamp lit (" + std::to_string(person) + ")");
		Check(before.reach(80 - 10, 92 - 10, up, false) == 0.0f, "repro: a person without the Actor flag shades themself");
		std::printf(
				"lamp scene: pool %.3f, largest step %.4f; person %.3f (before %.3f); wall %.3f (before %.3f)\n", first, worst,
				person, before.reach(80 - 10, 92 - 10, up, false), wall, before.reach(70 - 8, 64 - 8, south, false));
		Check(wall > 0.3f, "wall beside the lamp lit on its lamp side (" + std::to_string(wall) + ")");
		// Make_pixel: an NPC is Actor and Person; their ground pixels stay ground.
		uint8_t    sfc[4], nrm[4];
		Pixel_info npc;
		npc.actor = true;
		Make_pixel(Rec_rounded, 40, 128, 128, sfc, nrm, &npc);
		Check((sfc[2] & Actor) != 0 && sfc[3] == Person, "npc pixel: Actor flag, Person material");
		Make_pixel(Rec_ground, 0, 128, 128, sfc, nrm, &npc);
		Check((sfc[2] & Actor) == 0, "npc ground pixel stays ground");
	}

	void Flash_curve() {
		// Frames at 20 fps through a strike: off before, full then fading, at least 4 frames over half, then off.
		Check(Relit_flash(-1) == 0.0f, "flash: off before the strike");
		int   bright = 0;
		float last   = 2.0f;
		bool  falls  = true;
		for (int f = 0; f < 20; f++) {
			const float v = Relit_flash(50.0f * f);
			bright += v >= 0.5f ? 1 : 0;
			falls = falls && v <= last;
			last  = v;
		}
		Check(bright >= 4 && falls, "flash: " + std::to_string(bright) + " frames over half, never rising again");
		Check(Relit_flash(flash_end_ms) == 0.0f && Relit_flash(1000) == 0.0f, "flash: back to the night after it ends");
	}
	void Relit_defaults() {
		// Falloff: the soft light as the Shaded path's fit, or untouched with Britannia Relit's.
		Light l;
		l.x = 1, l.y = 2, l.z = 3, l.radius = 40, l.intensity = 2, l.flags = light_soft;
		Frame_blocks ours, relit;
		Fill_lights({l}, ours);
		Fill_lights({l}, relit, true);
		Check(ours.lights[3] == 40 * soft_radius && ours.lights[4] == 2 * soft_gain, "ours: the CPU curve fit");
		Check(relit.lights[3] == 40 && relit.lights[4] == 2, "relit: radius and intensity as they are");
		// Britannia Relit's lamps (their Light_for): a lamp (7) reaches 223.5 pixels at 3.8 times its linear colour.
		Light lamp;
		lamp.z = 16, lamp.flags = light_soft;
		Relit_lamp(7, 1.0f, 0.5f, 0.0f, lamp);
		Check(lamp.radius == 223.5f && std::abs(lamp.intensity - 3.8f) < 1e-5f && lamp.r == 1.0f
					  && std::abs(lamp.g - std::pow(0.5f, 2.2f)) < 1e-5f && lamp.b == 0.0f && lamp.z == 16,
			  "relit lamp: their radius, gain and linear colour");
		Check(Relit_brightness_of(120) == 7.0f && Relit_brightness_of(100) == 5.0f && Relit_brightness_of(0) == 0.5f,
			  "relit lamp: brightness from our percent");
		// The look's words.
		Look look;
		std::string error;
		Check(look.lamp_relit && look.sun_relit && look.tilt_shift == 0.0f && look.bloom > 0 && look.ao > 0, "defaults");
		Check(Parse_look("lamp_falloff ours\nsun_model ours\nbloom 0.5\nao 0\n", look, &error) && !look.lamp_relit && !look.sun_relit
					  && look.bloom == 0.5f && look.ao == 0.0f,
			  "lamp_falloff, sun_model, bloom, ao");
		Check(!Parse_look("sun_model bright\n", look, &error) && error.find("relit or ours") != std::string::npos, "bad model word");
		// Bloom is in the frame only with glow in it; ao is the setting.
		Frame_params p;
		p.width = 960, p.height = 600, p.sun_active = true;
		Frame_blocks b;
		Fill_frame(p, b);
		using namespace Layout_Frame;
		Check(b.at(effects)[0] == 0.0f && b.at(fx2)[3] == p.look.ao, "no glow in the frame: bloom 0; ao as the look says");
		p.has_glow = true;
		Fill_frame(p, b);
		Check(b.at(effects)[0] == p.look.bloom, "glow in the frame: bloom");
		// The roof map's place.
		p.roof_tx = 40, p.roof_ty = 50, p.inside = true, p.avatar_floor = 3;
		Fill_frame(p, b);
		Check(b.at(roofs)[0] == 40 && b.at(roofs)[1] == 50 && b.at(roofs)[2] == 1 && b.at(roofs)[3] == 3, "roofs block");
		// Britannia Relit's sun by the hour: low and warm early, white and high at noon, gone at night.
		Frame_params d;
		d.width = 960, d.height = 600, d.sun_active = true;
		Frame_blocks dawn, noon, night;
		d.hour = 6.0f;
		Fill_frame(d, dawn);
		d.hour = 13.0f;
		Fill_frame(d, noon);
		d.hour = 1.0f;
		Fill_frame(d, night);
		Check(noon.frame[sun_dir * 4 + 2] > 0.85f && dawn.frame[sun_dir * 4 + 2] < noon.frame[sun_dir * 4 + 2], "sun path: higher at noon");
		Check(noon.frame[sun_color * 4 + 2] / noon.frame[sun_color * 4] > dawn.frame[sun_color * 4 + 2] / dawn.frame[sun_color * 4],
			  "sun path: warmer at dawn");
		Check(night.frame[sun_color * 4] == 0 && night.frame[sun_color * 4 + 3] == 0, "sun path: no sun at night");
		Check(noon.frame[sun_color * 4 + 3] > 0.9f, "sun path: shadows at noon");
		// "ours" (or no hour) keeps the Shaded path's sun vector.
		Frame_params o = d;
		o.look.sun_relit = false;
		o.sun[0] = 0.6f, o.sun[1] = 0.4f, o.sun[2] = 1.2f, o.lift_ratio = 0.5f, o.sun_k = 1, o.sun_fade = 1;
		Frame_blocks ob;
		Fill_frame(o, ob);
		Frame_params n = o;
		n.hour         = -1.0f;
		n.look.sun_relit = true;
		Frame_blocks nb;
		Fill_frame(n, nb);
		Check(ob.frame == nb.frame, "sun_model ours and no hour: the same blocks");
	}
	float Len(const float* v) {
		return std::sqrt(v[0] * v[0] + v[1] * v[1] + v[2] * v[2]);
	}

	void Frames() {
		Frame_params p;
		p.width = 960, p.height = 600, p.lift_ratio = 0.5f, p.sun[0] = 0.6f, p.sun[1] = 0.4f, p.sun[2] = 1.2f, p.sun_active = true;
		p.light_count = 99;
		Frame_blocks b;
		Fill_frame(p, b);
		using namespace Layout_Frame;
		Check(b.at(tex_size)[0] == 960 && b.at(tex_size)[1] == 600 && b.at(view_rect)[2] == 960, "size");
		Check(std::fabs(Len(b.at(sun_dir)) - 1.0f) < 1e-4f, "sun direction is a unit vector");
		const float shadow = b.at(sun_dir)[3];
		Check(shadow >= 24 && shadow <= 600, "shadow length bounded");
		Check(b.at(sun_color)[0] > 2.0f && b.at(day_info)[1] > 2.0f, "day: sun colour on");
		Check(b.at(bounce)[3] == 64, "light count clamped to 64");
		// The glow flag casts no shadow.
		{
			Light g;
			g.flags = light_glow;
			Frame_blocks gb;
			Fill_lights({g}, gb);
			Check(gb.lights[7] == -1.0f, "glow: no shadow");
		}
		// A soft lamp: the wider radius and lower gain that fit the soft falloff.
		{
			Light s;
			s.radius = 100, s.r = s.g = s.b = 1, s.intensity = 1, s.flags = light_soft;
			Frame_blocks sb;
			Fill_lights({s}, sb);
			Check(sb.lights[3] == 100 * soft_radius && sb.lights[4] == soft_gain, "soft: radius and gain");
		}
		// Night: no sun colour, a darker sky.
		p.sun_active = false;
		Fill_frame(p, b);
		Check(b.at(sun_color)[0] == 0 && b.at(sun_color)[3] == 0 && b.at(day_info)[1] == 0, "night: sun colour zero");
		Check(b.at(sky)[0] < Look().sky[0], "night sky darker than the day's");
		// Sun below the horizon at dusk (k 0) is also off.
		p.sun_active = true, p.sun_k = 0;
		Fill_frame(p, b);
		Check(b.at(sun_color)[0] == 0, "sun_k 0: sun off");
		// A flat sun vector falls back to a default, and long shadows stay bounded.
		p.sun[0] = p.sun[1] = p.sun[2] = 0, p.sun_k = 1;
		Fill_frame(p, b);
		Check(std::fabs(Len(b.at(sun_dir)) - 1.0f) < 0.02f, "zero sun vector gets a default");
		p.sun[0] = 1, p.sun[1] = 0, p.sun[2] = 0.001f;
		Fill_frame(p, b);
		Check(b.at(sun_dir)[3] <= 600 && b.at(sun_dir)[3] >= 24, "low sun: shadow length bounded");
		p.sun[0] = 0, p.sun[1] = 0, p.sun[2] = 10;
		Fill_frame(p, b);
		Check(b.at(sun_dir)[3] >= 24 && b.at(sun_dir)[3] <= 600, "overhead sun: shadow length bounded");
		Check(b.frame.size() == static_cast<size_t>(vec4_count) * 4, "frame block size");
	}

	// The sky, sun and weather through the day.
	void Day() {
		using namespace Layout_Frame;
		Frame_params p;
		p.width = 960, p.height = 600, p.lift_ratio = 0.5f, p.sun_active = true;
		auto at = [&](float fade, float high) {
			p.sun[0] = 0.5f, p.sun[1] = 0.3f, p.sun[2] = high;
			p.sun_fade = fade, p.sun_k = fade;
			Frame_blocks b;
			Fill_frame(p, b);
			return b;
		};
		const Frame_blocks noon = at(1.0f, 1.6f), dawn = at(0.25f, 0.5f), dusk = at(0.1f, 0.3f);
		Check(noon.frame[sun_color * 4] > dawn.frame[sun_color * 4] && dawn.frame[sun_color * 4] > dusk.frame[sun_color * 4],
			  "sun weakens towards the horizon");
		const float noon_warmth = noon.frame[sun_color * 4 + 2] / noon.frame[sun_color * 4];
		const float dusk_warmth = dusk.frame[sun_color * 4 + 2] / dusk.frame[sun_color * 4];
		Check(dusk_warmth < noon_warmth, "a low sun is warmer (less blue)");
		Check(noon.frame[sky * 4] > dusk.frame[sky * 4] && dusk.frame[sky * 4] > 0.07f - 1e-4f, "sky dims towards night");
		Check(dawn.frame[sun_dir * 4 + 3] > noon.frame[sun_dir * 4 + 3], "shadows are longer when the sun is low");
		Check(dusk.frame[sun_dir * 4 + 3] <= 600 && noon.frame[sun_dir * 4 + 3] >= 24, "shadow length stays bounded");
		// Night: no sun, the night sky, no moon unless one is up.
		p.sun_active = false;
		Frame_blocks night;
		Fill_frame(p, night);
		Check(night.frame[sun_color * 4] == 0 && night.frame[sun_color * 4 + 1] == 0 && night.frame[sun_color * 4 + 2] == 0
					  && night.frame[sun_color * 4 + 3] == 0,
			  "night: sun colour zero");
		Check(night.frame[day_info * 4 + 1] == 0 && night.frame[moon2_color * 4 + 3] == 0, "night: no sun light, no second moon");
		// A moon up at night is the traced light; a dim moon too is the second.
		p.moon[0].up = true, p.moon[0].k = 1.0f, p.moon[0].dir[0] = 0.0f, p.moon[0].dir[1] = 0.6f, p.moon[0].dir[2] = 0.8f;
		p.moon[0].rgb[0] = 0.8f, p.moon[0].rgb[1] = 0.9f, p.moon[0].rgb[2] = 1.0f;
		p.moon[1]   = p.moon[0];
		p.moon[1].k = 0.5f;
		Frame_blocks moonlit;
		Fill_frame(p, moonlit);
		Check(moonlit.frame[sun_color * 4 + 2] > 0 && moonlit.frame[sun_color * 4 + 2] < 0.5f * Look().sun_gain,
			  "moon light is fainter than the sun");
		Check(std::fabs(moonlit.frame[sun_dir * 4 + 1] - 0.6f) < 1e-3f, "moon direction used");
		Check(moonlit.frame[moon2_color * 4 + 2] > 0 && moonlit.frame[moon2_color * 4 + 2] < moonlit.frame[sun_color * 4 + 2],
			  "second moon dimmer");
		// By day the sun wins over a moon.
		p.sun_active = true, p.sun_k = 1, p.sun_fade = 1, p.sun[2] = 1.6f;
		Frame_blocks daymoon;
		Fill_frame(p, daymoon);
		Check(daymoon.frame[sun_color * 4] > 2.0f && daymoon.frame[moon2_color * 4 + 3] == 0, "day: sun only");
		// Overcast: weaker, softer shadows, more cloud, a greyer sky.
		p.moon[0].up = p.moon[1].up = false;
		Frame_blocks clear;
		Fill_frame(p, clear);
		p.overcast = 1.0f, p.sun_k = 0.5f;
		Frame_blocks grey;
		Fill_frame(p, grey);
		Check(grey.frame[sun_color * 4] < clear.frame[sun_color * 4], "overcast: weaker sun");
		Check(grey.frame[sun_color * 4 + 3] < clear.frame[sun_color * 4 + 3], "overcast: softer shadows");
		Check(grey.frame[winter * 4 + 3] == 1.0f && clear.frame[winter * 4 + 3] == 0.0f, "overcast: cloud cover");
		const float spread_clear = clear.frame[sky * 4 + 2] - clear.frame[sky * 4];
		const float spread_grey  = grey.frame[sky * 4 + 2] - grey.frame[sky * 4];
		Check(spread_grey < spread_clear, "overcast: the sky is greyer");
		// Fog and lightning.
		p.overcast = 0, p.sun_k = 1, p.fog = 0.6f, p.flash = 1.0f;
		Frame_blocks fogged;
		Fill_frame(p, fogged);
		Check(fogged.frame[haze * 4 + 3] == 0.6f && clear.frame[haze * 4 + 3] == 0.0f, "fog amount");
		Check(fogged.frame[sky * 4] > clear.frame[sky * 4] + 0.4f, "lightning lights the sky");
		Check(fogged.frame[env * 4 + 1] > 0, "lamps glow in fog");
		// The look file's values reach the frame.
		Look look;
		Check(Parse_look("sun_gain 1\nsun 1 0 0\nsky 0 1 0\ngrade_light 1 2 3 4\n", look, nullptr), "look for the frame");
		p.look = look, p.fog = 0, p.flash = 0;
		Frame_blocks lit;
		Fill_frame(p, lit);
		Check(lit.frame[sun_color * 4] == 1.0f && lit.frame[sun_color * 4 + 1] == 0.0f, "look: sun colour and gain");
		p.lut_mix = 0.5f, p.lut_size = 33;
		Fill_frame(p, lit);
		Check(lit.frame[Layout_Frame::look * 4] == 0.5f && lit.frame[Layout_Frame::look * 4 + 1] == 33.0f,
			  "the look table's mix and size");
		p.lut_mix = 0;
		Fill_frame(p, lit);
		Check(lit.frame[sky * 4 + 1] == 1.0f && lit.frame[grade_light * 4 + 3] == 4.0f, "look: sky and grade");
		// Night grade, tilt-shift and vignette from the look file.
		Check(Parse_look("grade_light_night 1 1 1 2\ntilt_shift 0\nvignette 0.5\n", look, nullptr), "night grade and effects keys");
		p.look = look;
		Fill_frame(p, lit);
		Check(lit.frame[grade_light * 4 + 3] == look.grade_light[3] && lit.frame[effects * 4 + 1] == 0.0f
					  && lit.frame[effects * 4 + 2] == 0.5f,
			  "by day: the day grade; effects from the look");
		p.sun_active = false, p.sun_k = 0, p.sun_fade = 0;
		Fill_frame(p, lit);
		Check(lit.frame[grade_light * 4 + 3] == 2.0f, "by night: the night grade");
		Check(Look().tilt_shift == 0.0f && Look().vignette == 0.3f, "tilt-shift is off by default, the vignette Relit's (level 2)");
	}
}    // namespace

// NOLINTEND(bugprone-implicit-widening-of-multiplication-result)

int main() {
	try {
		Planes();
		Overhang();
		Materials();
		Look_file();
		Look_planes();
		Hd_lights();
		Roof_map();
		Relit_defaults();
		Lamp_heights();
		Flash_curve();
		Lights();
		Frames();
		Day();
	} catch (const std::exception& err) {
		std::printf("gpuworld_test: FAIL, exception: %s\n", err.what());
		return 1;
	}
	if (failures == 0) {
		std::printf("gpuworld_test: all passed\n");
	}
	return failures == 0 ? 0 : 1;
}
