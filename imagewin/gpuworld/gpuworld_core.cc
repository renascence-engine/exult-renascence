/*
 *  gpuworld_core.cc - See gpuworld_core.h.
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
 *  Sky, sun and grade values: Britannia Relit's compute_sky() for full
 *  daylight (Copyright (C) 2026 Britannia Relit, GPL-2.0-or-later, commit
 *  f2fdb21680d1b3383d1d5e1d78c749745df64479).
 */
#ifdef HAVE_CONFIG_H
#	include <config.h>
#endif
#include "gpuworld_core.h"

#include "gpuworld_layout.h"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdlib>
#include <sstream>

namespace Gpu_world_core {
	uint8_t Relit_material(Environment_core::Material cls) {
		using M = Environment_core::Material;
		switch (cls) {
		case M::stone:
		case M::wood:
		case M::snow:
		case M::glass:
		case M::ice:
		case M::metal:
			return Solid;
		case M::mud:
		case M::sand:
			return Sand;
		case M::water:
			return Water;
		case M::grass:
			return Grass;
		case M::roof:
			return Roof;
		case M::leaves:
			return Organic;
		case M::person:
			return Person;
		case M::unknown:
		case M::count:
			break;
		}
		return Material_default;
	}

	void Make_pixel(
			uint8_t facing, uint16_t height, uint8_t nx, uint8_t ny, uint8_t* surface, uint8_t* normals, const Pixel_info* info) {
		const int z     = std::clamp<int>(static_cast<int>(std::lround(height / 4.0)), 0, 255);
		uint8_t   flags = Face_top;
		uint8_t   mat   = Solid;
		switch (facing & Rec_mask) {
		case Rec_none:
			flags = Unlit;
			break;
		case Rec_ground:
			flags = Face_top | Ground;
			break;
		case Rec_south:
			flags = Face_south;
			break;
		case Rec_east:
			flags = Face_east;
			break;
		case Rec_rounded:
			mat = Organic;
			break;
		default:
			break;
		}
		int entry = 0;
		if (info) {
			if (info->material != Material_default) {
				mat = info->material;
			}
			if (info->raised && flags == Face_top) {
				mat |= material_raised;
			}
			if ((flags & Ground) == 0) {
				entry = std::clamp<int>(static_cast<int>(std::lround(info->entry / 4.0)), 0, z);
			}
		}
		surface[0] = static_cast<uint8_t>(z);
		surface[1] = static_cast<uint8_t>(entry);
		surface[2] = flags;
		surface[3] = mat;
		normals[0] = nx;
		normals[1] = ny;
		normals[2] = 0;
		normals[3] = 0;
	}

	void Make_row(
			int count, const uint8_t* facing, const uint16_t* height, const uint8_t* normal_xy, uint8_t* surface, uint8_t* normals,
			const Pixel_info* info) {
		for (int i = 0; i < count; i++) {
			Make_pixel(
					facing[i], height[i], normal_xy[size_t(i) * 2], normal_xy[size_t(i) * 2 + 1], surface + size_t(i) * 4,
					normals + size_t(i) * 4, info ? info + i : nullptr);
		}
	}

	bool Solid_in(const uint8_t* surface, float z) {
		const int flags = surface[2];
		if (flags & Unlit) {
			return false;
		}
		if (z >= static_cast<float>(surface[0]) - 0.5f) {
			return false;
		}
		if ((flags & 3) == Face_top) {
			return (surface[3] & material_raised) == 0 || z > static_cast<float>(surface[0]) - 2.0f;
		}
		return z > static_cast<float>(surface[1]) - 2.0f;
	}

	void Select_lights(std::vector<Light>& lights, size_t max) {
		auto power = [](const Light& l) {
			return l.intensity * l.radius * l.radius;
		};
		std::stable_sort(lights.begin(), lights.end(), [&](const Light& a, const Light& b) {
			return power(a) > power(b);
		});
		if (lights.size() > max) {
			lights.resize(max);
		}
	}

	int Occlusion_passes(int light_count) {
		// Pass 0 (sun, contact shadow, lights 0-1), then 2, 6 and 10 as far as there are lights.
		return light_count > 10 ? 4 : light_count > 6 ? 3 : light_count > 2 ? 2 : 1;
	}

	int First_light(int pass) {
		static const int first[max_occ_passes] = {0, 2, 6, 10};
		return first[std::clamp(pass, 0, max_occ_passes - 1)];
	}

	Frame_blocks::Frame_blocks()
			: frame(size_t(Layout_Frame::vec4_count) * 4, 0.0f), lights(size_t(Layout_Lights::vec4_count) * 4, 0.0f),
			  scene(size_t(Layout_Scene::vec4_count) * 4, 0.0f), prints(size_t(Layout_Prints::vec4_count) * 4, 0.0f) {}

	namespace {
		float Clamp01(float v) {
			return std::clamp(v, 0.0f, 1.0f);
		}

		float Mix(float a, float b, float t) {
			return a + (b - a) * t;
		}

		// Unit vector and shadow ray length of a direction (a flat or zero one gets a default).
		void Direction(float x, float y, float z, float out[3], float& shadow_len) {
			const float len = std::sqrt(x * x + y * y + z * z);
			if (len < 1e-4f) {
				out[0] = 0.3f, out[1] = 0.4f, out[2] = 0.86f;
			} else {
				out[0] = x / len, out[1] = y / len, out[2] = z / len;
			}
			const float sz = std::clamp(out[2], 0.05f, 1.0f);
			shadow_len     = std::clamp(std::max(64.0f / std::tan(std::asin(sz)), 90.0f / sz), 24.0f, 600.0f);
		}
	}    // namespace

	void Fill_frame(const Frame_params& p, Frame_blocks& b) {
		using namespace Layout_Frame;
		const Look& lk  = p.look;
		auto        set = [&](int i, float x, float y, float z, float w) {
            float* v = b.at(i);
            v[0] = x, v[1] = y, v[2] = z, v[3] = w;
		};
		const float gw = static_cast<float>(p.width), gh = static_cast<float>(p.height);
		set(tex_size, gw, gh, 1.0f, static_cast<float>(p.view_mode));
		// Our sun z is the sine of the elevation over tiles-per-lift: the unit vector is (x, y, z * lift_ratio).
		float dir[3];
		float shadow_len;
		Direction(p.sun[0], p.sun[1], p.sun[2] * p.lift_ratio, dir, shadow_len);
		const bool  day          = p.sun_active && p.sun_k > 0.0f;
		const float strength     = Clamp01(p.sun_k);
		const float fade         = Clamp01(p.sun_fade);
		const float over         = Clamp01(p.overcast);
		const float flash        = Clamp01(p.flash);
		float       sun_rgb[3]   = {0, 0, 0};
		float       sun_w        = 0.0f;
		float       light_dir[3] = {dir[0], dir[1], dir[2]};
		float       light_len    = shadow_len;
		if (day) {
			// Warm and low towards dawn and dusk, white at noon; overcast softens the shadows.
			for (int c = 0; c < 3; c++) {
				sun_rgb[c] = Mix(lk.sun_low[c], lk.sun[c], fade) * lk.sun_gain * strength;
			}
			sun_w = 0.95f * (1.0f - Clamp01(p.overcast_soften) * over);
		} else if (p.moon[0].up && p.moon[0].k > 0.0f) {
			// By night the brighter moon is the traced light (frame.glsl: sun_dir is "the sun or the moon").
			const Moon_in& m = p.moon[0];
			Direction(m.dir[0], m.dir[1], m.dir[2], light_dir, light_len);
			for (int c = 0; c < 3; c++) {
				sun_rgb[c] = m.rgb[c] * Clamp01(m.k) * lk.moon_gain;
			}
			sun_w = 0.6f;
		}
		set(sun_dir, light_dir[0], light_dir[1], light_dir[2], light_len);
		set(sun_color, sun_rgb[0], sun_rgb[1], sun_rgb[2], sun_w);
		// The sky and bounce light follow how much like day it is, by the sun's fade, and a flash of lightning adds to both.
		const float daylight = day ? fade : 0.0f;
		float       sky_rgb[3], bounce_rgb[3];
		for (int c = 0; c < 3; c++) {
			sky_rgb[c]    = Mix(lk.sky_night[c], lk.sky[c], daylight);
			bounce_rgb[c] = Mix(lk.bounce_night[c], lk.bounce[c], daylight);
		}
		if (over > 0.0f) {
			// Overcast: the sky gives an even, greyer light, a little more of it as the sun's goes.
			const float grey = (sky_rgb[0] + sky_rgb[1] + sky_rgb[2]) / 3.0f * (1.0f + 0.15f * over);
			for (float& c : sky_rgb) {
				c = Mix(c, grey, 0.6f * over);
			}
		}
		const float flash_sky[3] = {0.50f, 0.55f, 0.70f};
		for (int c = 0; c < 3; c++) {
			sky_rgb[c] += flash * flash_sky[c];
			bounce_rgb[c] += flash * 0.2f * flash_sky[c];
		}
		set(sky, sky_rgb[0], sky_rgb[1], sky_rgb[2], 1.0f);
		set(bounce, bounce_rgb[0], bounce_rgb[1], bounce_rgb[2], static_cast<float>(std::clamp(p.light_count, 0, max_lights)));
		const float fog       = Clamp01(p.fog);
		const float fog_light = Mix(0.25f, 1.0f, daylight);
		set(haze, lk.fog[0] * fog_light, lk.fog[1] * fog_light, lk.fog[2] * fog_light, fog);
		set(pass, 0.0f, 1.0f, 0.0f, 0.0f);    // x: first light, y: contact shadow strength.
		set(view_rect, 0, 0, gw, gh);
		// x: bloom (no bloom passes yet), y: tilt-shift, z: vignette, w: the height they are scaled by.
		set(effects, 0.0f, lk.tilt_shift, std::min(lk.vignette, 1.0f), gh);
		// The grade goes from the night's (cool, less saturated) to the day's with the daylight, as compute_sky() does.
		float gd[4], gl[4];
		for (int c = 0; c < 4; c++) {
			gd[c] = Mix(lk.grade_dark_night[c], lk.grade_dark[c], daylight);
			gl[c] = Mix(lk.grade_light_night[c], lk.grade_light[c], daylight);
		}
		set(grade_dark, gd[0], gd[1], gd[2], gd[3]);
		set(grade_light, gl[0], gl[1], gl[2], gl[3]);
		set(env, 0.0f, fog * 0.5f, 0.0f, 0.0f);    // Lamps glow in fog.
		set(winter, 0.0f, 0.0f, 0.0f, over);       // Cloud cover.
		set(day_info, daylight, day ? strength : 0.0f, light_dir[2], 0);
		// By night a second moon is Felucca's light.
		float moon2_rgb[3]   = {0, 0, 0};
		float moon2_dir_v[3] = {0, 0, 1};
		float moon2_len      = 24;
		float moon2_w        = 0;
		if (!day && p.moon[1].up && p.moon[1].k > 0.0f) {
			Direction(p.moon[1].dir[0], p.moon[1].dir[1], p.moon[1].dir[2], moon2_dir_v, moon2_len);
			for (int c = 0; c < 3; c++) {
				moon2_rgb[c] = p.moon[1].rgb[c] * Clamp01(p.moon[1].k) * lk.moon_gain;
			}
			moon2_w = 0.6f;
		}
		set(moon2_dir, moon2_dir_v[0], moon2_dir_v[1], moon2_dir_v[2], moon2_len);
		set(moon2_color, moon2_rgb[0], moon2_rgb[1], moon2_rgb[2], moon2_w);
		set(roofs, 0, 0, 0, 0);
		set(look, Clamp01(p.lut_mix), static_cast<float>(std::max(p.lut_size, 1)), 0, 0);
		set(crt4, 0, 0, 1, 1);
		set(depth_cue, 0, 0, 0, 0);
	}

	namespace {
		bool Read_floats(std::istringstream& in, float* out, int need, int most) {
			int         n = 0;
			std::string word;
			while (n < most && (in >> word)) {
				char*       end = nullptr;
				const float v   = std::strtof(word.c_str(), &end);
				if (end == word.c_str() || *end != '\0' || !std::isfinite(v) || v < 0.0f || v > 16.0f) {
					return false;
				}
				out[n++] = v;
			}
			std::string extra;
			return n >= need && !(in >> extra);
		}
	}    // namespace

	bool Parse_look(const std::string& text, Look& look, std::string* error) {
		Look               result;
		std::istringstream lines(text);
		std::string        line;
		int                number = 0;
		auto               bad    = [&](const std::string& why) {
            look = Look();
            if (error) {
                *error = "relit_look.txt: line " + std::to_string(number) + ": " + why;
            }
            return false;
		};
		while (std::getline(lines, line)) {
			number++;
			if (const auto hash = line.find('#'); hash != std::string::npos) {
				line.erase(hash);
			}
			std::istringstream in(line);
			std::string        key;
			if (!(in >> key)) {
				continue;
			}
			float v[4] = {0, 0, 0, 0};
			if (key == "sky" || key == "sky_night" || key == "bounce" || key == "bounce_night" || key == "sun" || key == "sun_low"
				|| key == "fog") {
				if (!Read_floats(in, v, 3, 3)) {
					return bad(key + " needs 3 numbers from 0 to 16");
				}
				float* dst = key == "sky"            ? result.sky
							 : key == "sky_night"    ? result.sky_night
							 : key == "bounce"       ? result.bounce
							 : key == "bounce_night" ? result.bounce_night
							 : key == "sun"          ? result.sun
							 : key == "sun_low"      ? result.sun_low
													 : result.fog;
				std::copy(v, v + 3, dst);
			} else if (key == "grade_dark" || key == "grade_light" || key == "grade_dark_night" || key == "grade_light_night") {
				if (!Read_floats(in, v, 4, 4)) {
					return bad(key + " needs 4 numbers from 0 to 16");
				}
				std::copy(
						v, v + 4,
						key == "grade_dark"         ? result.grade_dark
						: key == "grade_light"      ? result.grade_light
						: key == "grade_dark_night" ? result.grade_dark_night
													: result.grade_light_night);
			} else if (key == "sun_gain" || key == "moon_gain" || key == "tilt_shift" || key == "vignette") {
				if (!Read_floats(in, v, 1, 1)) {
					return bad(key + " needs 1 number from 0 to 16");
				}
				(key == "sun_gain"     ? result.sun_gain
				 : key == "moon_gain"  ? result.moon_gain
				 : key == "tilt_shift" ? result.tilt_shift
									   : result.vignette)
						= v[0];
			} else {
				return bad("unknown key '" + key + "'");
			}
		}
		look = result;
		return true;
	}

	void Fill_lights(const std::vector<Light>& lights, Frame_blocks& b) {
		std::fill(b.lights.begin(), b.lights.end(), 0.0f);
		int n = 0;
		for (const Light& l : lights) {
			if (n == max_lights) {
				break;
			}
			const bool  soft = (l.flags & light_soft) != 0;
			const float gain = soft ? l.intensity * soft_gain : l.intensity;
			// Position in the texture's world units (pixel + height), radius in pixels.
			float* v = &b.lights[static_cast<size_t>(3 * n) * 4];
			v[0]     = l.x + l.z;
			v[1]     = l.y + l.z;
			v[2]     = l.z;
			v[3]     = soft ? l.radius * soft_radius : l.radius;
			v[4]     = l.r * gain;
			v[5]     = l.g * gain;
			v[6]     = l.b * gain;
			v[7]     = (l.flags & light_glow) != 0 ? -1.0f : 0.0f;    // Steady; -1 - flicker: casts no shadow.
			n++;
		}
	}

	void Set_pass(Frame_blocks& b, float first_light) {
		b.at(Layout_Frame::pass)[0] = first_light;
	}
}    // namespace Gpu_world_core
