/*
 *  gpuworld_core.h - The parts of the Relit tier that need no SDL: the recorder's
 *  planes as Britannia Relit's two planes, light selection and the uniform blocks.
 *  Tested alone (gpuworld_test.cc), so the GPU passes can be split or moved later.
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
 *  The plane layout, the uniform blocks and the sky and sun values follow
 *  Britannia Relit's imagewin/gbuffer.h and lightrender.cc (Copyright (C) 2026
 *  Britannia Relit, GPL-2.0-or-later, https://github.com/britannia-relit/britannia-relit,
 *  commit f2fdb21680d1b3383d1d5e1d78c749745df64479).  Changed from there: the
 *  inputs come from our shaded-light recorder, and only the sun, the point
 *  lights and the grade are filled in.
 */
#ifndef GPUWORLD_CORE_H
#define GPUWORLD_CORE_H
#include "environment_core.h"

#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

namespace Gpu_world_core {
	// Surface plane flags, as imagewin/gbuffer.h of Britannia Relit.
	enum Surface_flags : uint8_t {
		Face_top   = 0,
		Face_east  = 1,
		Face_south = 2,
		Unlit      = 4,
		Ground     = 8,
		Actor      = 16    // A person (their gamerend.cc Object_stamp: Gbuf::Actor, material Person).
	};

	// Our recorder's faces (shadedlight.h: shaded_face_*).
	enum Recorder_face : uint8_t {
		Rec_none    = 0,
		Rec_ground  = 1,
		Rec_top     = 2,
		Rec_south   = 3,
		Rec_east    = 4,
		Rec_rounded = 5,
		Rec_mask    = 7
	};

	// Material codes of the surface plane's A channel (the low 4 bits; frame.glsl MAT_*, imagewin/gbuffer.h Gbuf::Material).
	enum Material : uint8_t {
		Solid            = 0,
		Organic          = 1,
		Roof             = 2,
		Person           = 3,
		Water            = 4,
		Swamp            = 5,
		Forest           = 6,
		Grass            = 7,
		Sand             = 8,
		Void             = 9,
		Polished         = 10,
		Cave             = 11,
		Track            = 12,
		Stone            = 13,
		Material_default = 0xff    // Not classified: the recorder's face decides.
	};
	// The flag bits above the 4 bits of material in the same byte (gbuffer.h Gbuf::Raised, Coastal, Laden, Dusted).
	// Raised: a thin thing held up off the ground (frame.glsl raised_of).  Coastal: an authored coast.  Laden: snow lies
	// thick on it (pines).  Dusted: snow only dusts it (small things, stony ground).
	constexpr uint8_t material_mask    = 15;
	constexpr uint8_t material_raised  = 0x10;
	constexpr uint8_t material_coastal = 0x20;
	constexpr uint8_t material_laden   = 0x40;
	constexpr uint8_t material_dusted  = 0x80;
	constexpr uint8_t material_flags   = material_coastal | material_laden | material_dusted;    // Those from data.
	// The Relit code of an environment.txt material class (Material_default for unknown), the one table that says so.
	uint8_t       Relit_material(Environment_core::Material cls);
	constexpr int max_lights      = 64;
	constexpr int max_occ_passes  = 4;
	constexpr int lights_per_pass = 4;    // Pass k traces lights first_light[k] up to the next.

	// What the recorder's face does not say about a pixel: where its object starts above the ground (the shadow ray
	// enters a south or east face only above it; same unit as the recorder's height, 1/16 lift), its material code
	// (Material_default: from the face) and whether a top is held up off the ground (a roof slab raised on walls).
	// flags: material_coastal, material_laden, material_dusted from the data (others are ignored).  glow and glow_kind are
	// the normal plane's last two bytes (imagewin/gbuffer.h: glow 32 = 1; kind 0 the pixel's own bright colours, 1-12 the
	// kinds there, 16-255 a magic aura of hue (kind - 16) / 239).
	struct Pixel_info {
		uint16_t entry     = 0;
		uint8_t  material  = Material_default;
		bool     raised    = false;
		uint8_t  flags     = 0;
		uint8_t  glow      = 0;
		uint8_t  glow_kind = 0;
		bool     actor     = false;    // An NPC's shape: the Actor flag and the Person material.
	};

	// One pixel's recorder values as the surface plane (Z front, Z entry, flags, material, each a byte) and the
	// normal plane (x, y, glow, glow kind).  Our height map is 1/16 lift and a lift is 4 pixels, so z in world units = height / 4.
	// info may be null (entry 0, material from the face).  Ground pixels always enter at 0.
	void Make_pixel(
			uint8_t facing, uint16_t height, uint8_t nx, uint8_t ny, uint8_t* surface, uint8_t* normals,
			const Pixel_info* info = nullptr);
	// A row of count pixels.  normal_xy holds 2 bytes a pixel (128 = flat); info is null or count entries.
	void Make_row(
			int count, const uint8_t* facing, const uint16_t* height, const uint8_t* normal_xy, uint8_t* surface, uint8_t* normals,
			const Pixel_info* info = nullptr);
	// ---- hd_lights.txt: what the surface of a shape is and whether it glows (Britannia Relit's data/hd_lights.txt rows).
	// One row a line, '#' comments, "[bg]" and "[si]" start the rows for that game (rows before any are for both).  Rows
	// read (their syntax):
	//   material <shape>[:<frame>] solid|rounded|stone|roof|water|swamp|forest|grass|sand|track|void|polished|cave
	//   light <shape> <frame>|* <brightness>|- <#rrggbb> <flicker> <height>   (only the brightness: the glow it gives)
	//   magic <shape> <#rrggbb>|own <strength 1-3> [aura|portal|energy|poison|sleep|rift]
	//   gold <shape>...  solid_shade <shape> <frames>|*  dragon <shape>...  drake <shape>...
	//   dusted <shape>...  laden <shape>...  surf <shape>...
	//   rounded <word>...  stony <word>...  roof <word>...   (name words, kept for the shape-volume code)
	//   glow <shape>[:<frame>] <strength> <kind>   (this tier's own: a glow byte and kind for any shape)
	// Every other row kind of that file (sprite, window, hide, joined, river, ...) is read past without a check.  A row of
	// a kind above with bad numbers ignores the whole file (Parse returns false, the table stays empty).
	struct Shape_row {
		int     material  = -1;       // A Material code, or -1: not given.
		uint8_t flags     = 0;        // material_coastal, material_laden, material_dusted.
		int     light     = -1;       // The brightness a light row gives (0 turns the glow off), or -1: the game's own.
		int     glow      = -1;       // The least glow byte (a magic row, a glow row, a dragon), or -1.
		int     kind      = -1;       // The glow kind, or -1.
		int     weak_kind = -1;       // A kind used only where nothing else glows (gold 11, solid_shade 12).
	};
	class Shape_look {
	public:
		bool empty() const {
			return rows_.empty();
		}
		// The row for a shape and frame: the shape's "any frame" row, then the frame's own on top of it.
		Shape_row Find(int shape, int frame) const;
		// Merges a row into the entry for (shape, frame); frame -1 is any frame.
		void Add(int shape, int frame, const Shape_row& row);
		std::vector<std::string> rounded, stony, roof;
		size_t size() const {
			return rows_.size();
		}
	private:
		struct Keyed {
			int64_t   key;
			Shape_row row;
		};
		std::vector<Keyed> rows_;    // Sorted by key.
		static int64_t     Key(int shape, int frame) {
			return int64_t(shape) * 4096 + (frame < 0 ? 4095 : frame % 4095);
		}
	};
	// Reads the text for game ("bg", "si" or "" for only the rows before a section) into look (cleared first).  False,
	// look empty and "hd_lights.txt: line N: why" in *error (may be null) on a bad row.
	bool Parse_shape_look(const std::string& text, const std::string& game, Shape_look& look, std::string* error);
	// The glow byte of a light of the game's brightness b (candle 1, torch 5, lamp 7): Britannia Relit's min(24 + 3b, 40).
	uint8_t Light_glow(int brightness);
	// A shape's Pixel_info from its row and the brightness of its game light (0 for none): material (Material_default when
	// no row gives one, so the caller falls back), flags, glow and glow kind as the rows say.  Existing fields are kept.
	void Apply_shape_row(const Shape_row& row, int object_light, Pixel_info& info);

	// The test of frame.glsl's solid_in: is the world point at height z inside the solid the surface texel
	// (4 bytes, Make_pixel's) describes?  The CPU twin of the shader's rule, so the overhang can be tested.
	bool          Solid_in(const uint8_t* surface, float z);
	constexpr int light_glow = 32;     // shaded_light_glow: a glow casts no shadow (checked in shadedlight.cc).
	constexpr int light_soft = 128;    // shaded_light_soft: the soft lamp falloff (checked in shadedlight.cc).
	// The shader's falloff is Britannia Relit's (frame.glsl), so a soft light gets a wider radius and a lower gain that
	// bring that curve closest to Shaded_soft_falloff: least squares over t = d^2 / R^2, RMS error 0.03 of the peak.
	constexpr float soft_radius = 1.275f;
	constexpr float soft_gain   = 0.829f;

	struct Light {
		float x = 0, y = 0, z = 0;    // Pixel position and height (pixel units).
		float radius = 0;             // Pixels.
		float r = 1, g = 1, b = 1, intensity = 1;
		int   flags = 0;
		// The light's own object (their Point_light half_x, half_y, z_min, z_max), in world units: shadow rays pass through
		// it and what is drawn in it, so a lamp post does not shade its own pool.  0 half sizes: no box.
		float half_x = 0, half_y = 0, z_min = 0, z_max = 0;
	};

	// Keeps the strongest max lights (intensity * radius^2), in that order; the
	// rest are dropped.  Ties keep their order.
	void Select_lights(std::vector<Light>& lights, size_t max = max_lights);
	// Which traced pass a light belongs to, and how many occlusion passes n lights need.
	int Occlusion_passes(int light_count);
	int First_light(int pass);

	// ---- relit_look.txt: the colours of the sky, sun and grade (hour-independent), in linear light.
	// Rows "KEY V V V [V]", '#' comments, later rows win; a bad line ignores the whole file (Parse returns false, the
	// defaults stay).  Keys: sky, sky_night, bounce, bounce_night (rgb), sun (rgb), sun_low (rgb: the sun's colour at
	// dawn and dusk), sun_gain (one value), grade_dark (rgb, saturation), grade_light (rgb, contrast), fog (rgb),
	// moon_gain (one value: how bright a moon's light is against its light in the CPU path), tilt_shift, vignette, bloom
	// and ao (one value each, 0 off), lamp_falloff and sun_model (the word relit or ours).
	struct Look {
		float sky[3]          = {0.20f, 0.235f, 0.31f};
		float sky_night[3]    = {0.16f, 0.175f, 0.26f};
		float bounce[3]       = {0.10f, 0.085f, 0.06f};
		float bounce_night[3] = {0.015f, 0.015f, 0.03f};
		float sun[3]          = {1.00f, 0.95f, 0.86f};
		float sun_low[3]      = {1.00f, 0.62f, 0.38f};
		float sun_gain        = 3.2f;
		float grade_dark[4]   = {0.93f, 0.92f, 1.06f, 1.10f};
		float grade_light[4]  = {1.04f, 1.01f, 0.95f, 1.06f};
		// By night (compute_sky's night grade); the frame mixes night and day grades by how much like day it is.
		float grade_dark_night[4]  = {0.90f, 0.95f, 1.10f, 0.92f};
		float grade_light_night[4] = {1.00f, 0.98f, 0.96f, 1.04f};
		float fog[3]               = {0.62f, 0.66f, 0.72f};
		float moon_gain            = 1.0f;
		float tilt_shift           = 0.0f;    // Blur towards the top and bottom (pixels at 768 high); 0 off (the default).
		float vignette             = 0.3f;    // Darkening towards the corners; 0 off.
		float bloom                = 1.6f;    // The halo round glowing things (Britannia Relit's level 2); 0 off.
		float ao                   = 1.2f;    // Ambient occlusion strength (level 2); 0 off.
		// Britannia Relit's lamp falloff (the soft lights at the radius the file gives) and sun (its path across the sky by
		// the hour, its colour and the warm grade at dawn and dusk): on by default.  "ours" gives the Shaded path's
		// curve fit and the sun vector of the Shaded path.
		bool lamp_relit = true;
		bool sun_relit  = true;
	};

	// Reads the file's text into look (starting from the defaults).  False, look back at the defaults and
	// "relit_look.txt: line N: why" in *error (may be null) on a bad line.  Empty text is fine (defaults).
	bool Parse_look(const std::string& text, Look& look, std::string* error);

	// A moon as the sky light at night (the CPU path's moon_dir and light made into a unit direction and colour).
	struct Moon_in {
		bool  up     = false;
		float dir[3] = {0, 0, 1};    // Unit vector towards it.
		float k      = 0;            // Strength 0-1, weather and phase included.
		float rgb[3] = {1, 1, 1};
	};

	// The sun and the frame, in the recorder's units.
	struct Frame_params {
		int     width = 0, height = 0;
		float   sun[3]          = {0, 0, 1};    // Our sun vector: x, y tiles, z lifts per tile.
		float   sun_k           = 1;            // The sun's strength now (time of day, fog, overcast), 0-1.
		float   sun_fade        = 1;            // 0 at night, 1 in full day: below 1 the sun is low and warm.
		float   overcast        = 0;            // 1 while the palette is the overcast one.
		float   overcast_soften = 0.5f;         // How much overcast softens shadows (Shaded_light_params).
		float   fog             = 0;            // The fog's amount 0-1 (0 = none).
		float   flash           = 0;            // Lightning, 0-1.
		float   lift_ratio      = 0.5f;         // Pixels per lift over pixels per tile.
		bool    sun_active      = false;
		int     light_count     = 0;
		int     view_mode       = 0;    // Debug view of the shaders (0 = normal).
		float   lut_mix         = 0;    // How much of the look's colour table shows (0 = none), and its size on an axis.
		int     lut_size        = 1;
		Moon_in moon[2];    // Brighter (traced), dimmer; only at night.
		Look    look;
		// The game's hour (0 up to 24, with the minutes): Britannia Relit's sun path follows it (Look::sun_relit).  Below 0:
		// not known, the Shaded path's sun vector is used.  The day's length, sunrise and the sun's highest elevation
		// (degrees) are Britannia Relit's U7 values until the seasons feed theirs.
		float hour         = -1.0f;
		bool  sun_outdoors = true;    // The sun may shine (outdoors, not in a dungeon): with the hour it replaces sun_active.
		// World pixel (8 to a tile) of the screen's top-left corner: patterns fixed to the world (ao.frag's 4x4 turn).
		float world_x = 0.0f, world_y = 0.0f;
		float sunrise    = 5.0f;
		float day_length = 16.0f;
		float sun_peak   = 62.0f;
		// Glow in the frame (a pixel's glow byte above 0): without it the halo passes are skipped and bloom is 0.
		bool has_glow = false;
		// The roof map (Make_roof_map): world tile of its [0, 0] corner, whether the Avatar is inside (roofs hidden) and the
		// Avatar's lift over the land; has_roof_map false: none (the shaders see an open sky).
		bool has_roof_map = false;
		int  roof_tx = 0, roof_ty = 0;
		bool inside       = false;
		int  avatar_floor = 0;
	};

	// The uniform blocks of frame.glsl (vec4 counts from gpuworld_layout.h).
	struct Frame_blocks {
		Frame_blocks();
		std::vector<float> frame, lights, scene, prints;

		float* at(int vec4) {
			return &frame[static_cast<size_t>(vec4) * 4];
		}
	};

	void Fill_frame(const Frame_params& p, Frame_blocks& b);
	// Packs the lights (position + height shift, radius, colour x intensity) into the lights block.  relit_falloff false
	// (the default): a soft light gets the wider radius and lower gain that fit the Shaded path's curve; true: the radius
	// and intensity are packed as they are, so the shader's own (Britannia Relit's) falloff shows.
	void Fill_lights(const std::vector<Light>& lights, Frame_blocks& b, bool relit_falloff = false);
	// Britannia Relit's light for a brightness on the game's scale (candle 1, torch 5, lamp 7), as Light_for() in their
	// gamerend.cc: radius 24 + 18 b + 1.5 b^2 pixels, the colour (given 0-1 sRGB, made linear) times 1 + 0.4 b.  Sets
	// radius, r, g, b and intensity; position, height and flags are kept.
	void Relit_lamp(float brightness, float srgb_r, float srgb_g, float srgb_b, Light& l);
	// The game-scale brightness of a light from our shaded_light.txt brightness (percent; the formula's 50 + 10 b).
	float Relit_brightness_of(float percent);
	// The lightning flash on the Relit path, 0-1, ms after the strike: full for flash_hold_ms, then easing to 0 by
	// flash_end_ms (the game's own flash is one 25-50 ms tick).
	constexpr float flash_hold_ms = 120.0f;
	constexpr float flash_end_ms  = 520.0f;
	float           Relit_flash(float ms);
	// CPU twins of the shaders, for tests: frame.glsl's falloff(), and occlusion.frag's light_visibility() with
	// trace.glsl's trace() and solid_in() on a surface plane (w x h texels, Make_pixel's 4 bytes each), for one light
	// packed by Fill_lights (12 floats).  Leaves out the roof, ceiling, land, leaves, figures and carpets.  The point is
	// texel (tx, ty) moved 1 unit along the normal n (as occlusion.frag starts its rays).
	float Falloff(float dist, float radius);
	float Light_visibility(const uint8_t* surface, int w, int h, int tx, int ty, const float n[3], const float* light);

	// ---- The roof map (Britannia Relit's Light_frame::roof_map, imagewin/lightrender.h).
	constexpr int roof_map_w     = 192;    // Tiles across and down.  The texture is twice as tall: the lie of the land under.
	constexpr int roof_map_h     = 160;
	constexpr int roof_map_bytes = 4;    // Per tile: lowest roof over the ground, over the Avatar's floor (lifts, 255 none), then
										 // the lowest bottom and highest top of solid things (blue, alpha; 0 none).
	constexpr size_t roof_map_size = size_t(roof_map_bytes) * roof_map_w * roof_map_h;    // One half (the roof half).
	// The roof map as the texture's bytes (2 * roof_map_size: the roofs, then the land, all level): shelter holds
	// shelter_w x shelter_h bytes, one a tile, row by row, for the world tiles from (0, 0) of the map; a tile at or above
	// min_shelter has a roof roof_lift lifts up, over the ground and the floor.  A null shelter is an open sky.
	void Make_roof_map(const uint8_t* shelter, int shelter_w, int shelter_h, int min_shelter, int roof_lift, uint8_t* out);
	// Sets the first light the occlusion pass traces, and the step of a blur pass (one source texel along its direction, in
	// texture coordinates; bloom.frag).
	void Set_pass(Frame_blocks& b, float first_light, float step_x = 0.0f, float step_y = 0.0f);
}    // namespace Gpu_world_core
#endif
