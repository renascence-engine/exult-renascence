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
		Ground     = 8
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

	// Material codes of the surface plane's A channel (the low 4 bits; frame.glsl MAT_*).
	enum Material : uint8_t {
		Solid            = 0,
		Organic          = 1,
		Roof             = 2,
		Person           = 3,
		Water            = 4,
		Forest           = 6,
		Grass            = 7,
		Sand             = 8,
		Material_default = 0xff    // Not classified: the recorder's face decides.
	};

	// Bit 16 of the material byte: a thin thing held up off the ground (frame.glsl raised_of).
	constexpr uint8_t material_raised = 16;
	// The Relit code of an environment.txt material class (Material_default for unknown), the one table that says so.
	uint8_t       Relit_material(Environment_core::Material cls);
	constexpr int max_lights      = 64;
	constexpr int max_occ_passes  = 4;
	constexpr int lights_per_pass = 4;    // Pass k traces lights first_light[k] up to the next.

	// What the recorder's face does not say about a pixel: where its object starts above the ground (the shadow ray
	// enters a south or east face only above it; same unit as the recorder's height, 1/16 lift), its material code
	// (Material_default: from the face) and whether a top is held up off the ground (a roof slab raised on walls).
	struct Pixel_info {
		uint16_t entry    = 0;
		uint8_t  material = Material_default;
		bool     raised   = false;
	};

	// One pixel's recorder values as the surface plane (Z front, Z entry, flags, material, each a byte) and the
	// normal plane (x, y, 0, 0).  Our height map is 1/16 lift and a lift is 4 pixels, so z in world units = height / 4.
	// info may be null (entry 0, material from the face).  Ground pixels always enter at 0.
	void Make_pixel(
			uint8_t facing, uint16_t height, uint8_t nx, uint8_t ny, uint8_t* surface, uint8_t* normals,
			const Pixel_info* info = nullptr);
	// A row of count pixels.  normal_xy holds 2 bytes a pixel (128 = flat); info is null or count entries.
	void Make_row(
			int count, const uint8_t* facing, const uint16_t* height, const uint8_t* normal_xy, uint8_t* surface, uint8_t* normals,
			const Pixel_info* info = nullptr);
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
	// moon_gain (one value: how bright a moon's light is against its light in the CPU path).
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
		float tilt_shift           = 2.5f;    // Blur towards the top and bottom (pixels at 768 high); 0 off.
		float vignette             = 0.3f;    // Darkening towards the corners; 0 off.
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
	// Packs the lights (position + height shift, radius, colour x intensity) into the lights block.
	void Fill_lights(const std::vector<Light>& lights, Frame_blocks& b);
	// Sets the first light the occlusion pass traces.
	void Set_pass(Frame_blocks& b, float first_light);
}    // namespace Gpu_world_core
#endif
