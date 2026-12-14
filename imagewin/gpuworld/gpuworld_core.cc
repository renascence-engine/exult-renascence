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
			if (info->actor && (flags & (Unlit | Ground)) == 0) {
				flags = static_cast<uint8_t>(flags | Actor);
				mat   = Person;
			}
			if (info->raised && flags == Face_top) {
				mat |= material_raised;
			}
			mat |= info->flags & material_flags;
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
		normals[2] = info ? info->glow : 0;
		normals[3] = info ? info->glow_kind : 0;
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
		if ((flags & 3) == Face_top && (flags & Actor) == 0) {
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

	namespace {
		float Smoothstep(float lo, float hi, float x) {
			const float t = Clamp01((x - lo) / (hi - lo));
			return t * t * (3.0f - 2.0f * t);
		}

		float Luminance(const float c[3]) {
			return 0.2126f * c[0] + 0.7152f * c[1] + 0.0722f * c[2];
		}

		// Britannia Relit's Light_frame::sun_direction (imagewin/lightrender.cc): the sun climbs to peak degrees at the middle
		// of the day, crossing from the east through the south to the west; by night it sinks as fast as it set.  Returns the
		// daylight 0-1 and the elevation in degrees.
		float Relit_sun(const Frame_params& p, float dir[3], float& elevation) {
			constexpr float pi           = 3.14159265f;
			const float     length       = std::clamp(p.day_length, 1.0f, 23.0f);
			const float     day_t        = (p.hour - p.sunrise) / length;
			const bool      up           = day_t > 0 && day_t < 1;
			const float     night_length = 24.0f - length;
			const float     sunset       = p.sunrise + length;
			const float     night_t      = std::fmod(p.hour - sunset + 48.0f, 24.0f) / night_length;
			elevation                    = up ? p.sun_peak * std::sin(pi * day_t)
											  : -p.sun_peak * night_length / length * std::sin(pi * std::clamp(night_t, 0.0f, 1.0f));
			const float az = pi * std::clamp(day_t, 0.0f, 1.0f);
			const float a  = std::max(elevation, 4.0f) * pi / 180.0f;
			dir[0]         = std::cos(az) * std::cos(a);
			dir[1]         = std::sin(az) * std::cos(a);
			dir[2]         = std::sin(a);
			return Smoothstep(-3.0f, 14.0f, elevation);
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
		// The sun: Britannia Relit's path by the hour (Look::sun_relit) when the hour is known, else the Shaded path's own.
		// Our sun z is the sine of the elevation over tiles-per-lift: the unit vector is (x, y, z * lift_ratio).
		const bool relit_sun = lk.sun_relit && p.hour >= 0.0f;
		float      dir[3];
		float      shadow_len;
		float      sun_daylight = 0.0f, warm = 0.0f;
		if (relit_sun) {
			float elevation = 0.0f;
			float unit[3];
			sun_daylight = Relit_sun(p, unit, elevation);
			warm         = 1.0f - Smoothstep(4.0f, 30.0f, elevation);
			Direction(unit[0], unit[1], unit[2], dir, shadow_len);
		} else {
			Direction(p.sun[0], p.sun[1], p.sun[2] * p.lift_ratio, dir, shadow_len);
		}
		const bool  day          = relit_sun ? p.sun_outdoors && sun_daylight > 0.0f : p.sun_active && p.sun_k > 0.0f;
		const float strength     = Clamp01(p.sun_k);
		const float fade         = relit_sun ? sun_daylight : Clamp01(p.sun_fade);
		const float over         = Clamp01(p.overcast);
		const float flash        = Clamp01(p.flash);
		float       sun_rgb[3]   = {0, 0, 0};
		float       sun_w        = 0.0f;
		float       light_dir[3] = {dir[0], dir[1], dir[2]};
		float       light_len    = shadow_len;
		if (day && relit_sun) {
			// compute_sky(): warm and low towards dawn and dusk, white at noon, nothing before the sun is well up; cloud takes
			// most of it and most of its shadows.
			const float k = lk.sun_gain * sun_daylight * Smoothstep(0.06f, 0.25f, sun_daylight) * (1.0f - 0.8f * over);
			for (int c = 0; c < 3; c++) {
				sun_rgb[c] = Mix(lk.sun[c], lk.sun_low[c], warm) * k;
			}
			sun_w = 0.95f * (1.0f - 0.85f * over);
		} else if (day) {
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
		if (relit_sun) {    // The sky is warmer at dawn and dusk.
			sky_rgb[0] += 0.08f * warm * daylight;
			sky_rgb[1] += 0.03f * warm * daylight;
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
		// x: bloom (0 with no glow in the frame), y: tilt-shift, z: vignette, w: the height they are scaled by.
		set(effects, p.has_glow ? lk.bloom : 0.0f, lk.tilt_shift, std::min(lk.vignette, 1.0f), gh);
		// The grade goes from the night's (cool, less saturated) to the day's with the daylight, as compute_sky() does.  By
		// day the file's grade_dark and grade_light are the warm (dawn, dusk) and the plain end of Britannia Relit's:
		// the day's grade runs between them and the plain other end by how low the sun is.
		float gd[4], gl[4];
		for (int c = 0; c < 4; c++) {
			float dark_day  = lk.grade_dark[c];
			float light_day = lk.grade_light[c];
			if (relit_sun) {
				constexpr float plain_dark[4] = {0.95f, 0.98f, 1.05f, 1.10f}, warm_light[4] = {1.08f, 0.97f, 0.88f, 1.06f};
				dark_day  = c < 3 ? Mix(plain_dark[c], lk.grade_dark[c], warm) : lk.grade_dark[c] + 0.05f * warm;
				light_day = c < 3 ? Mix(lk.grade_light[c], warm_light[c], warm) : lk.grade_light[c];
			}
			gd[c] = Mix(lk.grade_dark_night[c], dark_day, daylight);
			gl[c] = Mix(lk.grade_light_night[c], light_day, daylight);
		}
		set(grade_dark, gd[0], gd[1], gd[2], gd[3]);
		set(grade_light, gl[0], gl[1], gl[2], gl[3]);
		set(env, 0.0f, fog * 0.5f, 0.0f, 0.0f);    // Lamps glow in fog.
		set(env2, 0.0f, 0.0f, p.world_x, p.world_y);    // zw: world pixel of the screen's corner.
		set(winter, 0.0f, 0.0f, 0.0f, over);       // Cloud cover.
		// x: as bright as day (the sky and the sun's light together; daylight() of frame.glsl ramps it), y: the sun's light,
		// z: how high the light is.
		const float day_key = day ? Luminance(sun_rgb) : 0.0f;
		set(day_info, Luminance(sky_rgb) + day_key, day_key, light_dir[2], 0);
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
		set(roofs, static_cast<float>(p.roof_tx), static_cast<float>(p.roof_ty), p.inside ? 1.0f : 0.0f,
			static_cast<float>(p.avatar_floor));
		set(fx2, 0, 0, 0, lk.ao);    // x rim light, y detail, z stereo off, w ambient occlusion.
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
			} else if (
					key == "sun_gain" || key == "moon_gain" || key == "tilt_shift" || key == "vignette" || key == "bloom"
					|| key == "ao") {
				if (!Read_floats(in, v, 1, 1)) {
					return bad(key + " needs 1 number from 0 to 16");
				}
				(key == "sun_gain"       ? result.sun_gain
				 : key == "moon_gain"    ? result.moon_gain
				 : key == "tilt_shift"   ? result.tilt_shift
				 : key == "vignette"     ? result.vignette
				 : key == "bloom"        ? result.bloom
									     : result.ao)
						= v[0];
			} else if (key == "lamp_falloff" || key == "sun_model") {
				std::string word, extra;
				if (!(in >> word) || (in >> extra) || (word != "relit" && word != "ours")) {
					return bad(key + " needs the word relit or ours");
				}
				(key == "lamp_falloff" ? result.lamp_relit : result.sun_relit) = word == "relit";
			} else {
				return bad("unknown key '" + key + "'");
			}
		}
		look = result;
		return true;
	}

	void Fill_lights(const std::vector<Light>& lights, Frame_blocks& b, bool relit_falloff) {
		std::fill(b.lights.begin(), b.lights.end(), 0.0f);
		int n = 0;
		for (const Light& l : lights) {
			if (n == max_lights) {
				break;
			}
			const bool  soft = (l.flags & light_soft) != 0 && !relit_falloff;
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
			v[8]     = l.half_x;
			v[9]     = l.half_y;
			v[10]    = l.z_min;
			v[11]    = l.z_max;
			n++;
		}
	}

	void Relit_lamp(float brightness, float srgb_r, float srgb_g, float srgb_b, Light& l) {
		const float b = std::max(brightness, 0.0f);
		l.radius      = 24.0f + 18.0f * b + 1.5f * b * b;
		l.intensity   = 1.0f + 0.4f * b;
		l.r           = std::pow(Clamp01(srgb_r), 2.2f);
		l.g           = std::pow(Clamp01(srgb_g), 2.2f);
		l.b           = std::pow(Clamp01(srgb_b), 2.2f);
	}

	float Relit_brightness_of(float percent) {
		return std::max((percent - 50.0f) / 10.0f, 0.5f);
	}

	float Relit_flash(float ms) {
		if (ms < 0.0f || ms >= flash_end_ms) {
			return 0.0f;
		}
		if (ms <= flash_hold_ms) {
			return 1.0f;
		}
		const float t = 1.0f - (ms - flash_hold_ms) / (flash_end_ms - flash_hold_ms);
		return t * t;
	}

	float Falloff(float dist, float radius) {
		const float x      = dist / radius;
		const float window = std::clamp(1.0f - x * x, 0.0f, 1.0f);
		const float k      = 0.2f * radius;
		return window * window * (k * k) / (k * k + dist * dist) * 1.4f;
	}

	float Light_visibility(const uint8_t* surface, int w, int h, int tx, int ty, const float n[3], const float* light) {
		const uint8_t* g0   = surface + (static_cast<size_t>(ty) * w + tx) * 4;
		const float    z0   = static_cast<float>(g0[0]);
		const float    P[3] = {static_cast<float>(tx) + 0.5f + z0 + n[0], static_cast<float>(ty) + 0.5f + z0 + n[1], z0 + n[2]};
		float          d[3] = {light[0] - P[0], light[1] - P[1], light[2] - P[2]};
		const float    dist = std::sqrt(d[0] * d[0] + d[1] * d[1] + d[2] * d[2]);
		if (dist >= light[3] || dist < 0.001f) {
			return 1.0f;
		}
		for (float& c : d) {
			c /= dist;
		}
		const float per_unit = std::max(std::abs(d[0] - d[2]), std::abs(d[1] - d[2]));
		const float stepd    = per_unit > 0.25f ? 1.0f / per_unit : 4.0f;
		const int   steps    = static_cast<int>(std::min(dist / stepd, 400.0f));
		for (int i = 1; i <= steps; i++) {
			const float Q[3] = {P[0] + d[0] * stepd * i, P[1] + d[1] * stepd * i, P[2] + d[2] * stepd * i};
			const bool  skip = std::abs(Q[0] - light[0]) < light[8] && std::abs(Q[1] - light[1]) < light[9] && Q[2] > light[10]
							  && Q[2] < light[11];
			const int sx = static_cast<int>(std::floor(Q[0] - Q[2])), sy = static_cast<int>(std::floor(Q[1] - Q[2]));
			if (skip || sx < 0 || sy < 0 || sx >= w || sy >= h) {
				continue;
			}
			const uint8_t* g = surface + (static_cast<size_t>(sy) * w + sx) * 4;
			if (!Solid_in(g, Q[2])) {
				continue;
			}
			const float hit[3]
					= {static_cast<float>(sx) + 0.5f + g[0], static_cast<float>(sy) + 0.5f + g[0], static_cast<float>(g[0])};
			if (light[8] > 0.0f && std::abs(hit[0] - light[0]) < light[8] + 3.0f && std::abs(hit[1] - light[1]) < light[9] + 3.0f
				&& hit[2] > light[10] + 1.5f && hit[2] < light[11] + 1.0f) {
				continue;    // The light's own post.
			}
			if ((g[2] & Actor) != 0) {
				continue;    // People shade as capsules (not twinned).
			}
			return 0.0f;
		}
		return 1.0f;
	}

	// ---- hd_lights.txt rows.
	Shape_row Shape_look::Find(int shape, int frame) const {
		auto at = [&](int64_t key) -> const Shape_row* {
			const auto it = std::lower_bound(rows_.begin(), rows_.end(), key, [](const Keyed& k, int64_t v) {
				return k.key < v;
			});
			return it != rows_.end() && it->key == key ? &it->row : nullptr;
		};
		Shape_row   out;
		const auto* any   = at(Key(shape, -1));
		const auto* exact = frame >= 0 ? at(Key(shape, frame)) : nullptr;
		for (const Shape_row* r : {any, exact}) {
			if (!r) {
				continue;
			}
			out.material  = r->material >= 0 ? r->material : out.material;
			out.flags     = static_cast<uint8_t>(out.flags | r->flags);
			out.light     = r->light >= 0 ? r->light : out.light;
			out.glow      = r->glow >= 0 ? r->glow : out.glow;
			out.kind      = r->kind >= 0 ? r->kind : out.kind;
			out.weak_kind = r->weak_kind >= 0 ? r->weak_kind : out.weak_kind;
		}
		return out;
	}

	void Shape_look::Add(int shape, int frame, const Shape_row& row) {
		const int64_t key = Key(shape, frame);
		auto          it  = std::lower_bound(rows_.begin(), rows_.end(), key, [](const Keyed& k, int64_t v) {
            return k.key < v;
		});
		if (it == rows_.end() || it->key != key) {
			it = rows_.insert(it, Keyed{key, Shape_row()});
		}
		Shape_row& r = it->row;
		r.material   = row.material >= 0 ? row.material : r.material;
		r.flags      = static_cast<uint8_t>(r.flags | row.flags);
		r.light      = row.light >= 0 ? row.light : r.light;
		r.glow       = row.glow >= 0 ? row.glow : r.glow;
		r.kind       = row.kind >= 0 ? row.kind : r.kind;
		r.weak_kind  = row.weak_kind >= 0 ? row.weak_kind : r.weak_kind;
	}

	uint8_t Light_glow(int brightness) {
		return static_cast<uint8_t>(brightness > 0 ? std::min(24 + brightness * 3, 40) : 0);
	}

	void Apply_shape_row(const Shape_row& row, int object_light, Pixel_info& info) {
		if (row.material >= 0) {
			info.material = static_cast<uint8_t>(row.material);
		}
		info.flags = static_cast<uint8_t>(info.flags | (row.flags & material_flags));
		// The glow of a light: the row's own brightness, else the game's for the object.
		const int brightness = row.light >= 0 ? row.light : object_light;
		int       glow       = Light_glow(brightness);
		int       kind       = row.kind >= 0 ? row.kind : 0;
		if (row.glow >= 0) {
			glow = std::max(glow, row.glow);
		}
		// Gold and the leaves of palms shine by themselves in no way: only where nothing else glows.
		if (glow == 0 && kind == 0 && row.weak_kind >= 0) {
			kind = row.weak_kind;
		}
		info.glow      = static_cast<uint8_t>(glow);
		info.glow_kind = static_cast<uint8_t>(kind);
	}

	namespace {
		bool Whole_int(const std::string& word, int lo, int hi, int& out) {
			if (word.empty()) {
				return false;
			}
			char*      end = nullptr;
			const long v   = std::strtol(word.c_str(), &end, 10);
			if (*end != '\0' || v < lo || v > hi) {
				return false;
			}
			out = static_cast<int>(v);
			return true;
		}

		// "<shape>" or "<shape>:<frame>".
		bool Shape_and_frame(const std::string& word, int& shape, int& frame) {
			const auto colon = word.find(':');
			frame            = -1;
			if (colon == std::string::npos) {
				return Whole_int(word, 0, 0xffff, shape);
			}
			return Whole_int(word.substr(0, colon), 0, 0xffff, shape) && Whole_int(word.substr(colon + 1), 0, 4094, frame);
		}

		bool Colour(const std::string& word, float rgb[3]) {
			if (word.size() != 7 || word[0] != '#') {
				return false;
			}
			for (size_t i = 1; i < 7; i++) {
				if (!std::isxdigit(static_cast<unsigned char>(word[i]))) {
					return false;
				}
			}
			for (int c = 0; c < 3; c++) {
				rgb[c] = static_cast<float>(std::strtol(word.substr(1 + size_t(c) * 2, 2).c_str(), nullptr, 16)) / 255.0f;
			}
			return true;
		}

		int Material_code(const std::string& name) {
			static const struct {
				const char* name;
				int         code;
			} table[] = {{"solid", Solid},   {"rounded", Organic}, {"stone", Stone}, {"roof", Roof},     {"water", Water},
						 {"swamp", Swamp},   {"forest", Forest},   {"grass", Grass}, {"sand", Sand},     {"track", Track},
						 {"void", Void},     {"polished", Polished}, {"cave", Cave}};
			for (const auto& t : table) {
				if (name == t.name) {
					return t.code;
				}
			}
			return -1;
		}
	}    // namespace

	bool Parse_shape_look(const std::string& text, const std::string& game, Shape_look& look, std::string* error) {
		Shape_look         result;
		std::istringstream lines(text);
		std::string        line;
		int                number  = 0;
		bool               in_mine = true;    // Rows before any section are for every game.
		auto               bad     = [&](const std::string& why) {
            look = Shape_look();
            if (error) {
                *error = "hd_lights.txt: line " + std::to_string(number) + ": " + why;
            }
            return false;
		};
		while (std::getline(lines, line)) {
			number++;
			// A comment starts at a '#' at the start of the line or followed by a space (a colour, #ffb060, starts with one).
			for (size_t i = 0; i < line.size(); i++) {
				if (line[i] == '#'
					&& (line.find_first_not_of(" \t") == i || i + 1 == line.size()
						|| std::isspace(static_cast<unsigned char>(line[i + 1])))) {
					line.erase(i);
					break;
				}
			}
			std::istringstream in(line);
			std::string        key;
			if (!(in >> key)) {
				continue;
			}
			if (key[0] == '[') {
				in_mine = key == "[" + game + "]";
				continue;
			}
			if (!in_mine) {
				continue;
			}
			std::vector<std::string> args;
			for (std::string w; in >> w;) {
				args.push_back(w);
			}
			int       shape = 0, frame = -1;
			Shape_row row;
			if (key == "material") {
				if (args.size() != 2 || !Shape_and_frame(args[0], shape, frame) || (row.material = Material_code(args[1])) < 0) {
					return bad("material needs <shape>[:<frame>] and a material name");
				}
				result.Add(shape, frame, row);
			} else if (key == "light") {
				int b = -1;
				if (args.size() != 6 || !Whole_int(args[0], 0, 0xffff, shape) || !(args[1] == "*" || Whole_int(args[1], 0, 4094, frame))
					|| !(args[2] == "-" || Whole_int(args[2], 0, 1000, b))) {
					return bad("light needs <shape> <frame>|* <brightness>|- <colour> <flicker> <height>");
				}
				if (args[1] == "*") {
					frame = -1;
				}
				row.light = args[2] == "-" ? -1 : b;
				if (row.light >= 0) {
					result.Add(shape, frame, row);
				}
			} else if (key == "magic") {
				float rgb[3] = {1, 1, 1};
				int   strength;
				const bool own = args.size() >= 2 && args[1] == "own";
				if (args.size() < 3 || args.size() > 4 || !Whole_int(args[0], 0, 0xffff, shape) || !(own || Colour(args[1], rgb))
					|| !Whole_int(args[2], 1, 3, strength)) {
					return bad("magic needs <shape> <#rrggbb>|own <strength 1-3> [style]");
				}
				static const char* styles[] = {"aura", "portal", "energy", "poison", "sleep", "rift"};
				int                style    = 0;
				if (args.size() == 4) {
					style = -1;
					for (int i = 0; i < 6; i++) {
						if (args[3] == styles[i]) {
							style = i;
						}
					}
					if (style < 0) {
						return bad("magic style " + args[3] + " is not aura, portal, energy, poison, sleep or rift");
					}
				}
				row.kind = 2 + style;
				if (style == 0 && !own) {
					// The hue of the colour as a kind 16-255.
					const float mx = std::max({rgb[0], rgb[1], rgb[2]}), mn = std::min({rgb[0], rgb[1], rgb[2]});
					float       h  = 0;
					if (mx > mn) {
						h = mx == rgb[0] ? (rgb[1] - rgb[2]) / (mx - mn)
											: mx == rgb[1] ? 2 + (rgb[2] - rgb[0]) / (mx - mn) : 4 + (rgb[0] - rgb[1]) / (mx - mn);
						h = std::fmod(h / 6 + 1, 1.0f);
					}
					row.kind = 16 + static_cast<int>(std::lround(h * 239));
				}
				row.glow = 10 + 10 * strength;
				result.Add(shape, -1, row);
			} else if (key == "glow") {
				int strength, kind;
				if (args.size() != 3 || !Shape_and_frame(args[0], shape, frame) || !Whole_int(args[1], 0, 255, strength)
					|| !Whole_int(args[2], 0, 255, kind)) {
					return bad("glow needs <shape>[:<frame>] <strength 0-255> <kind 0-255>");
				}
				row.glow = strength;
				row.kind = kind;
				result.Add(shape, frame, row);
			} else if (key == "solid_shade") {
				if (args.size() != 2 || !Whole_int(args[0], 0, 0xffff, shape)) {
					return bad("solid_shade needs <shape> <frames>|*");
				}
				row.weak_kind = 12;
				if (args[1] == "*") {
					result.Add(shape, -1, row);
				} else {
					std::istringstream frames(args[1]);
					for (std::string f; std::getline(frames, f, ',');) {
						if (!Whole_int(f, 0, 4094, frame)) {
							return bad("solid_shade frames are numbers with commas, or *");
						}
						result.Add(shape, frame, row);
					}
				}
			} else if (key == "gold" || key == "dragon" || key == "drake" || key == "dusted" || key == "laden" || key == "surf") {
				if (key == "gold") {
					row.weak_kind = 11;
				} else if (key == "dragon" || key == "drake") {
					row.kind = key == "dragon" ? 9 : 10;
					row.glow = 32;
				} else {
					row.flags = key == "dusted" ? material_dusted : key == "laden" ? material_laden : material_coastal;
				}
				for (const std::string& w : args) {
					if (!Whole_int(w, 0, 0xffff, shape)) {
						return bad(key + " needs shape numbers");
					}
					result.Add(shape, -1, row);
				}
			} else if (key == "rounded" || key == "stony" || key == "roof") {
				std::vector<std::string>& words = key == "rounded" ? result.rounded : key == "stony" ? result.stony : result.roof;
				words.insert(words.end(), args.begin(), args.end());
			}
			// Any other row kind belongs to Britannia Relit's other passes (sprite, window, hide, river, ...): read past.
		}
		look = std::move(result);
		return true;
	}

	void Make_roof_map(const uint8_t* shelter, int shelter_w, int shelter_h, int min_shelter, int roof_lift, uint8_t* out) {
		// The roofs: 255 (none) in the first two bytes of a tile, nothing solid (0) in the others.
		for (size_t i = 0; i < size_t(roof_map_w) * roof_map_h; i++) {
			out[i * roof_map_bytes]     = 255;
			out[i * roof_map_bytes + 1] = 255;
			out[i * roof_map_bytes + 2] = 0;
			out[i * roof_map_bytes + 3] = 0;
		}
		// The land under them, all level and not drawn raised.
		std::fill(out + roof_map_size, out + 2 * roof_map_size, uint8_t(0));
		if (!shelter) {
			return;
		}
		const uint8_t lift = static_cast<uint8_t>(std::clamp(roof_lift, 1, 254));
		for (int y = 0; y < std::min(shelter_h, int(roof_map_h)); y++) {
			for (int x = 0; x < std::min(shelter_w, int(roof_map_w)); x++) {
				if (shelter[size_t(y) * size_t(shelter_w) + size_t(x)] >= min_shelter) {
					uint8_t* t = out + (size_t(y) * roof_map_w + size_t(x)) * roof_map_bytes;
					t[0] = t[1] = lift;
				}
			}
		}
	}

	void Set_pass(Frame_blocks& b, float first_light, float step_x, float step_y) {
		float* v = b.at(Layout_Frame::pass);
		v[0]     = first_light;
		v[2]     = step_x;
		v[3]     = step_y;
	}
}    // namespace Gpu_world_core
