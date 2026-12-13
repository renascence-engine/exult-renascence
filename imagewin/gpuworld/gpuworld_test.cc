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

#include <cmath>
#include <cstdio>
#include <exception>
#include <string>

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
		Check(b.at(sun_color)[0] > 2.0f && b.at(day_info)[0] == 1, "day: sun colour on");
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
		Check(b.at(sun_color)[0] == 0 && b.at(sun_color)[3] == 0 && b.at(day_info)[0] == 0, "night: sun colour zero");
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
		Check(night.frame[day_info * 4] == 0 && night.frame[moon2_color * 4 + 3] == 0, "night: no day, no second moon");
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
		Check(Look().tilt_shift == 2.5f && Look().vignette == 0.3f, "effects defaults as Relit's (level 2)");
	}
}    // namespace

// NOLINTEND(bugprone-implicit-widening-of-multiplication-result)

int main() {
	try {
		Planes();
		Overhang();
		Materials();
		Look_file();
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
