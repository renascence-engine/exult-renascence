/*
Copyright (C) 2026 The Exult Team
This program is free software; you can redistribute it and/or
modify it under the terms of the GNU General Public License
as published by the Free Software Foundation; either version 2
of the License, or (at your option) any later version.
This program is distributed in the hope that it will be useful,
but WITHOUT ANY WARRANTY; without even the implied warranty of
MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
GNU General Public License for more details.
You should have received a copy of the GNU General Public License
along with this program; if not, write to the Free Software
Foundation, Inc., 59 Temple Place - Suite 330, Boston, MA  02111-1307, USA.
*/
#ifdef HAVE_CONFIG_H
#	include <config.h>
#endif
#include "Hires_assets.h"
#include "Hires_bars.h"
#include "Hires_face_pass.h"

#include <cstring>
#include <iostream>
using namespace Hires;
static int failures = 0;
#define CHECK(cond)                                                                       \
	do {                                                                                  \
		if (!(cond)) {                                                                    \
			std::cerr << __FILE__ << ':' << __LINE__ << ": CHECK failed: " #cond << '\n'; \
			++failures;                                                                   \
		}                                                                                 \
	} while (0)

static void put32(std::vector<uint8_t>& v, size_t at, uint32_t x) {
	for (int i = 0; i < 4; ++i) {
		v[at + i] = uint8_t(x >> (8 * i));
	}
}

// A FLEX with a palette, a manifest and the given sprite records.
static std::vector<uint8_t> make_flex(const std::string& manifest, const std::vector<std::vector<uint8_t>>& sprites) {
	std::vector<std::vector<uint8_t>> recs;
	std::vector<uint8_t>              pal(1024, 0);
	for (int i = 0; i < 255; ++i) {
		pal[static_cast<size_t>(i) * 4]     = uint8_t(i);
		pal[static_cast<size_t>(i) * 4 + 1] = uint8_t(255 - i);
		pal[static_cast<size_t>(i) * 4 + 2] = 7;
		pal[static_cast<size_t>(i) * 4 + 3] = 255;
	}
	recs.push_back(pal);
	recs.emplace_back(manifest.begin(), manifest.end());
	for (const auto& s : sprites) {
		recs.push_back(s);
	}
	std::vector<uint8_t> f(0x80 + recs.size() * 8, 0);
	put32(f, 0x50, 0xffff1a00U);
	put32(f, 0x54, uint32_t(recs.size()));
	put32(f, 0x58, 0xccU);
	for (size_t i = 0; i < recs.size(); ++i) {
		put32(f, 0x80 + i * 8, uint32_t(f.size()));
		put32(f, 0x80 + i * 8 + 4, uint32_t(recs[i].size()));
		f.insert(f.end(), recs[i].begin(), recs[i].end());
	}
	return f;
}

// A 2x2 sprite, hotspot (1,1): indices 1 2 / 3 255 as one literal run.
static std::vector<uint8_t> sprite_2x2() {
	return {2, 0, 2, 0, 1, 0, 1, 0, 3, 1, 2, 3, 255};
}

static void test_scale() {
	CHECK(nearest_scale(4.0f, {2, 3, 4}) == 4);
	CHECK(nearest_scale(2.0f, {2, 3, 4}) == 2);
	CHECK(nearest_scale(3.4f, {2, 3, 4}) == 3);
	CHECK(nearest_scale(3.6f, {2, 3, 4}) == 4);
	CHECK(nearest_scale(2.5f, {2, 3}) == 3);    // tie: the larger
	CHECK(nearest_scale(1.0f, {2, 3, 4}) == 2);
	CHECK(nearest_scale(9.0f, {2, 4}) == 4);
	CHECK(nearest_scale(4.0f, {}) == 0);
}

static void test_packbits() {
	std::vector<uint8_t> out;
	const uint8_t        run[] = {254, 9, 1, 5, 6};    // 3 x 9, then 5 6
	CHECK(unpack_bits(run, sizeof(run), 5, out));
	CHECK(out.size() == 5 && out[0] == 9 && out[2] == 9 && out[3] == 5 && out[4] == 6);
	CHECK(!unpack_bits(run, sizeof(run), 6, out));    // stream too short
	CHECK(!unpack_bits(run, sizeof(run), 4, out));    // would overrun the wanted size
	CHECK(!unpack_bits(run, 2, 5, out));              // truncated run
	CHECK(!unpack_bits(nullptr, 0, 1, out));
	CHECK(unpack_bits(nullptr, 0, 0, out));
}

static void test_assets() {
	Assets     a;
	const auto good = make_flex("# test\nshapes 10 2 4 2\nfaces 3 0 2 2\n", {sprite_2x2(), sprite_2x2()});
	CHECK(a.load(good));
	CHECK(!a.empty());
	CHECK(a.scales() == (std::vector<int>{2, 4}));
	CHECK(a.has(0, 10, 2, 4) && !a.has(0, 10, 2, 2) && a.has(4, 3, 0, 2));
	CHECK(a.palette()[255] == 0 && a.palette()[1] == 0xff01fe07u);
	Sprite s;
	CHECK(a.find(0, 10, 2, 4, s));
	CHECK(s.w == 2 && s.h == 2 && s.hotx == 1 && s.hoty == 1 && s.px.size() == 4 && s.px[3] == 255);
	CHECK(!a.find(0, 11, 2, 4, s));    // no row: the caller falls back
	// Malformed input never loads, never crashes.
	Assets b;
	CHECK(!b.load({}));
	CHECK(!b.load(std::vector<uint8_t>(0x200, 0)));
	auto bad = good;
	put32(bad, 0x50, 1);
	CHECK(!b.load(bad));
	for (size_t cut : {size_t(0x7f), size_t(0x90), good.size() - 3}) {
		CHECK(!b.load(std::vector<uint8_t>(good.begin(), good.begin() + long(cut))));
	}
	CHECK(b.empty());
	CHECK(!b.load(make_flex("shapes 1 0 4 9\n", {sprite_2x2()})));     // record out of range
	CHECK(!b.load(make_flex("nowhere 1 0 4 2\n", {sprite_2x2()})));    // unknown source
	CHECK(!b.load(make_flex("shapes 1 0 99 2\n", {sprite_2x2()})));    // absurd scale
	// A row whose record is damaged loads, but find() refuses it.
	Assets c;
	CHECK(c.load(make_flex(
			"shapes 1 0 4 2\n", {
										{2, 0, 2, 0, 0, 0, 0, 0, 7}
    })));    // wants 4 bytes, has 1
	CHECK(!c.find(0, 1, 0, 4, s));
	CHECK(c.load(make_flex(
			"shapes 1 0 4 2\n", {
										{0, 0, 0xff, 0xff, 0, 0, 0, 0, 7}
    })));    // zero width
	CHECK(!c.find(0, 1, 0, 4, s));
	CHECK(c.load(make_flex(
			"shapes 1 0 4 2\n", {
										{0xff, 0xff, 0xff, 0xff, 0, 0, 0, 0}
    })));    // huge
	CHECK(!c.find(0, 1, 0, 4, s));
	CHECK(Assets::source_from_name("gumps") == 1 && Assets::source_from_name("x") == -1);
	CHECK(std::strcmp(Assets::source_name(4), "faces") == 0 && Assets::source_name(99)[0] == 0);
}

static void test_resample() {
	Sprite s;
	CHECK(resample(s, 1, 1).px.empty());    // empty in, empty out
	s.w = s.h      = 2;
	s.hotx         = 1;
	s.hoty         = 1;
	s.px           = {1, 2, 3, 4};
	const Sprite d = resample(s, 2, 1);
	CHECK(d.w == 4 && d.h == 4 && d.hotx == 2 && d.px[0] == 1 && d.px[3] == 2 && d.px[15] == 4);
	CHECK(resample(s, 1, 0).px.empty());
	CHECK(resample(s, 100, 1).px.empty());
	const Sprite u = resample(s, 3, 2);
	CHECK(u.w == 3 && u.h == 3);
}

static void test_pixel_scale() {
	Sprite s;
	s.w    = 3;
	s.h    = 3;
	s.hotx = 1;
	s.hoty = 2;
	// A diagonal edge: Scale2x rounds it off, using only the source's indices.
	s.px           = {1, 255, 255, 1, 1, 255, 1, 1, 1};
	const Sprite d = pixel_scale(s, 2);
	CHECK(d.w == 6 && d.h == 6 && d.hotx == 2 && d.hoty == 4);
	CHECK(d.px[2 * 6 + 3] == 255);    // the corner of the inner step is cut
	for (const uint8_t p : d.px) {
		CHECK(p == 1 || p == 255);
	}
	const Sprite t = pixel_scale(s, 3);
	CHECK(t.w == 9 && t.h == 9 && t.hotx == 3);
	const Sprite q = pixel_scale(s, 4);
	CHECK(q.w == 12 && q.hoty == 8);
	// A flat sprite stays flat.
	Sprite f;
	f.w = f.h = 2;
	f.px      = {7, 7, 7, 7};
	for (const uint8_t p : pixel_scale(f, 3).px) {
		CHECK(p == 7);
	}
	CHECK(pixel_scale(s, 5).px.empty());
	CHECK(pixel_scale(Sprite(), 2).px.empty());
}

static void test_bars() {
	// 32x3 game pixels at 4x: 128x12 native, 1 px edge, inner 126x10.
	Bar_layout b = layout_bar(50, 100, 10, 20, 32, 3, 4.0f);
	CHECK(b.outer.x == 40 && b.outer.y == 80 && b.outer.w == 128 && b.outer.h == 12);
	CHECK(b.fill.w == 63 && b.fill.h == 10 && b.fill.x == 41 && b.fill.y == 81);
	b = layout_bar(100, 100, 0, 0, 32, 3, 4.0f);
	CHECK(b.fill.w == 126);
	b = layout_bar(250, 100, 0, 0, 32, 3, 4.0f);    // over max clamps
	CHECK(b.fill.w == 126);
	b = layout_bar(99999, 100000, 0, 0, 32, 3, 4.0f);    // nearly full never reads as full
	CHECK(b.fill.w == 125);
	b = layout_bar(1, 100000, 0, 0, 32, 3, 4.0f);    // not empty: at least one pixel
	CHECK(b.fill.w == 1);
	b = layout_bar(0, 100, 0, 0, 32, 3, 4.0f);
	CHECK(b.fill.w == 0 && b.outer.w == 128);
	b = layout_bar(-5, 100, 0, 0, 32, 3, 4.0f);
	CHECK(b.fill.w == 0);
	b = layout_bar(5, 0, 0, 0, 32, 3, 4.0f);    // max 0: empty, no divide by zero
	CHECK(b.fill.w == 0);
	b = layout_bar(5, 10, 0, 0, 0, 3, 4.0f);    // zero size
	CHECK(b.outer.w == 0 && b.fill.w == 0);
	b = layout_bar(5, 10, 0, 0, 32, 3, 0.0f);
	CHECK(b.outer.w == 0);
	b = layout_bar(5, 10, 0, 0, 32, 3, 1e9f);    // huge scale refused
	CHECK(b.outer.w == 0);
	b = layout_bar(5, 10, 0, 0, 32, 2, 1.0f);    // too small for an edge and a fill
	CHECK(b.fill.w == 0);
	const Rgba red{200, 20, 20, 255};
	CHECK(bar_row(red, 0, 1, 8).r == 200);
	const Rgba top = bar_row(red, 0, 10, 8);
	const Rgba bot = bar_row(red, 9, 10, 8);
	CHECK(top.r > bot.r && top.a == 255);
	CHECK(bar_steps(10, 8) == 8 && bar_steps(0, 8) == 1 && bar_steps(3, 0) == 1);
	const Rgba m = mix({0, 0, 0, 0}, {100, 100, 100, 200}, 0.5f);
	CHECK(m.r == 50 && m.a == 100);
	CHECK(mix({0, 0, 0, 0}, {10, 10, 10, 10}, 9.0f).r == 10);
}

// An own-palette 2x2 record: palette of 3 colours, indices 0 1 / 2 255.
static std::vector<uint8_t> face_2x2_own() {
	return {2, 0x80, 2, 0, 0, 0, 0, 0, 3, 255, 0, 0, 255, 0, 255, 0, 255, 0, 0, 255, 255, 3, 0, 1, 2, 255};
}

static void test_faces_format() {
	Assets a;
	// scale 16 is allowed for faces only
	CHECK(a.load(make_flex("faces 5 0 16 2\nfaces 5 0 2 3\n", {face_2x2_own(), sprite_2x2()})));
	CHECK(a.scales(4) == (std::vector<int>{2, 16}) && a.scales(0).empty());
	Assets b;
	CHECK(!b.load(make_flex("shapes 5 0 16 2\n", {sprite_2x2()})));
	CHECK(!b.load(make_flex("faces 5 0 33 2\n", {sprite_2x2()})));
	Sprite   s;
	uint32_t pal[256];
	CHECK(!a.find(4, 5, 0, 16, s));    // the HUD reader refuses an own-palette record
	CHECK(a.find_own(4, 5, 0, 16, s, pal));
	CHECK(s.w == 2 && s.h == 2 && s.px.size() == 4 && s.px[0] == 0 && s.px[1] == 1 && s.px[2] == 2 && s.px[3] == 255);
	CHECK(pal[0] == 0xffff0000u && pal[1] == 0xff00ff00u && pal[2] == 0xff0000ffu);
	CHECK(a.find_own(4, 5, 0, 2, s, pal) && pal[1] == 0xff01fe07u);    // a plain record gets the set palette
	CHECK(a.find(4, 5, 0, 2, s));
	// Damaged own-palette records load but are refused: short palette, zero colours, index past the table.
	Assets c;
	CHECK(c.load(make_flex(
			"faces 1 0 4 2\n", {
									   {2, 0x80, 2, 0, 0, 0, 0, 0, 9, 1, 2}
    })));
	CHECK(!c.find_own(4, 1, 0, 4, s, pal));
	CHECK(c.load(make_flex(
			"faces 1 0 4 2\n", {
									   {2, 0x80, 2, 0, 0, 0, 0, 0, 0, 3, 0, 1, 2, 3}
    })));
	CHECK(!c.find_own(4, 1, 0, 4, s, pal));
	CHECK(c.load(make_flex(
			"faces 1 0 4 2\n", {
									   {2, 0x80, 2, 0, 0, 0, 0, 0, 1, 1, 2, 3, 255, 3, 0, 1, 2, 255}
    })));
	CHECK(!c.find_own(4, 1, 0, 4, s, pal));    // indices 1, 2 with a one-colour palette
}

static Sprite solid(int w, int h, uint8_t v) {
	Sprite s;
	s.w = w;
	s.h = h;
	s.px.assign(size_t(w) * size_t(h), v);
	return s;
}

static void test_face_pass() {
	int x, y, w, h;
	CHECK(fit_box(100, 200, 50, 50, x, y, w, h) && w == 25 && h == 50 && x == 12 && y == 0);
	CHECK(fit_box(200, 100, 50, 50, x, y, w, h) && w == 50 && h == 25 && x == 0 && y == 12);
	CHECK(fit_box(1, 1000, 10, 10, x, y, w, h) && w == 1 && h == 10);
	CHECK(!fit_box(0, 5, 10, 10, x, y, w, h) && !fit_box(5, 5, 0, 10, x, y, w, h));
	CHECK(!fit_box(5, 5, 100000, 10, x, y, w, h) && !fit_box(99999, 5, 10, 10, x, y, w, h));
	CHECK(resize_nearest(solid(4, 4, 7), 2, 8).px.size() == 16);
	CHECK(resize_nearest(solid(4, 4, 7), 0, 8).px.empty() && resize_nearest(solid(0, 4, 7), 2, 8).px.empty());
	// A game face 4x4 (index 9), a box of 12x12 display pixels: ratio 3, Scale3x, no set.
	Game_face g;
	g.px     = solid(4, 4, 9);
	g.pal[9] = 0xff112233u;
	Face_image img;
	CHECK(compose_face(nullptr, 1, 0, 4, 4, &g, 12, 12, img));
	CHECK(!img.from_set && img.scale == 3 && img.w == 12 && img.h == 12 && img.px[0] == 9 && img.pal[9] == 0xff112233u
		  && img.pal[255] == 0);
	// The same face in a tall box: proportions kept, centred.
	CHECK(compose_face(nullptr, 1, 0, 4, 4, &g, 12, 24, img));
	CHECK(img.w == 12 && img.h == 12 && img.x == 0 && img.y == 6);
	// Ratio under 1.5: no scaler, resampled.
	CHECK(compose_face(nullptr, 1, 0, 4, 4, &g, 4, 4, img) && img.scale == 1 && img.w == 4);
	// Ratio 8: Scale2x twice (nearest of 2, 3, 4 is 4), then resampled up.
	CHECK(compose_face(nullptr, 1, 0, 4, 4, &g, 32, 32, img) && img.scale == 4 && img.w == 32);
	// Nothing to draw from.
	CHECK(!compose_face(nullptr, 1, 0, 4, 4, nullptr, 12, 12, img));
	CHECK(!compose_face(nullptr, 1, 0, 0, 4, &g, 12, 12, img) && !compose_face(nullptr, 1, 0, 4, 4, &g, 0, 12, img));
	CHECK(!compose_face(nullptr, 1, 0, 4, 4, &g, 5000, 12, img));
	// A set with the face at scale 4 and 16: ratio 16 picks the 16 entry, ratio 3 the 4 entry.
	Assets set;
	CHECK(set.load(make_flex("faces 5 0 16 2\nfaces 5 0 4 2\n", {face_2x2_own(), face_2x2_own()})));
	CHECK(compose_face(&set, 5, 0, 1, 1, &g, 16, 16, img) && img.from_set && img.scale == 16 && img.w == 16);
	CHECK(img.pal[0] == 0xffff0000u && img.pal[255] == 0 && img.px[0] == 0 && img.px[15] == 1);
	CHECK(compose_face(&set, 5, 0, 1, 1, &g, 3, 3, img) && img.scale == 4);
	// An entry-less face falls back to the game's pixels; a damaged entry does too.
	CHECK(compose_face(&set, 6, 0, 4, 4, &g, 12, 12, img) && !img.from_set);
	Assets bad;
	CHECK(bad.load(make_flex(
			"faces 5 0 4 2\n", {
									   {2, 0x80, 2, 0, 0, 0, 0, 0, 9, 1}
    })));
	CHECK(compose_face(&bad, 5, 0, 4, 4, &g, 12, 12, img) && !img.from_set);
	CHECK(!compose_face(&bad, 5, 0, 4, 4, nullptr, 12, 12, img));
	Assets empty;
	CHECK(compose_face(&empty, 5, 0, 4, 4, &g, 12, 12, img) && !img.from_set);
}

// Full bodies (docs/full_body_portraits.md): the `bodies` source, the scale choice, the fit and the fallbacks.
static std::vector<uint8_t> body_own(int w, int h) {
	// w x h indices all 0, one opaque colour (red), own palette, as one PackBits run per up-to-128 bytes.
	std::vector<uint8_t> r
			= {uint8_t(w & 0xff), uint8_t((w >> 8) | 0x80), uint8_t(h & 0xff), uint8_t(h >> 8), 0, 0, 0, 0, 1, 255, 0, 0, 255};
	size_t left = size_t(w) * size_t(h);
	while (left > 0) {
		const size_t n = std::min<size_t>(left, 128);
		r.push_back(uint8_t(257 - n));
		r.push_back(0);
		left -= n;
	}
	return r;
}

static void test_bodies() {
	Assets a;
	// scales 1-32 for bodies; 52x78 canvas at scale 1 and 2
	CHECK(a.load(
			make_flex("bodies 7 0 1 2\nbodies 7 0 2 3\nbodies 9 1 32 4\n", {body_own(52, 78), body_own(104, 156), sprite_2x2()})));
	const int src = Assets::source_from_name("bodies");
	CHECK(src == 8 && std::strcmp(Assets::source_name(src), "bodies") == 0);
	CHECK(a.scales(src) == (std::vector<int>{1, 2, 32}));
	Assets b;
	CHECK(!b.load(make_flex("bodies 7 0 33 2\n", {sprite_2x2()})));    // over 32
	CHECK(!b.load(make_flex("bodies 7 0 0 2\n", {sprite_2x2()})));     // under 1
	CHECK(has_body(&a, 7, 0) && has_body(&a, 9, 1) && !has_body(&a, 8, 0) && !has_body(&a, 7, 1));
	CHECK(!has_body(nullptr, 7, 0));
	Face_image img;
	// a box of 2 display pixels per game pixel picks scale 2, filled exactly
	CHECK(compose_body(&a, 7, 0, 104, 156, img) && img.from_set && img.scale == 2 && img.w == 104 && img.h == 156);
	CHECK(img.pal[0] == 0xffff0000u && img.pal[255] == 0 && img.px[0] == 0);
	// a wide box: the figure keeps its 2:3 shape and is centred
	CHECK(compose_body(&a, 7, 0, 300, 156, img) && img.w == 104 && img.h == 156 && img.x == 98 && img.y == 0);
	// a tall box: width-limited
	CHECK(compose_body(&a, 7, 0, 52, 400, img) && img.scale == 1 && img.w == 52 && img.h == 78 && img.y == 161);
	// a tiny box resizes down
	CHECK(compose_body(&a, 7, 0, 3, 3, img) && img.scale == 1 && img.w == 2 && img.h == 3);
	// ratio 1.5 is a tie between 1 and 2: the larger
	CHECK(compose_body(&a, 7, 0, 78, 117, img) && img.scale == 2 && img.w == 78 && img.h == 117);
	// no body: the caller keeps the face
	CHECK(!compose_body(&a, 8, 0, 104, 156, img));
	CHECK(!compose_body(nullptr, 7, 0, 104, 156, img));
	CHECK(!compose_body(&a, 7, 0, 0, 156, img) && !compose_body(&a, 7, 0, 104, 5000, img));
	// a face row is not a body
	Assets f;
	CHECK(f.load(make_flex("faces 7 0 4 2\n", {body_own(4, 4)})));
	CHECK(!has_body(&f, 7, 0) && !compose_body(&f, 7, 0, 104, 156, img));
	// a damaged record (truncated) loads but falls back; a good scale is used instead
	Assets d;
	CHECK(d.load(make_flex(
			"bodies 7 0 2 2\nbodies 7 0 1 3\n", {
														{2, 0x80, 2, 0},
                                                        body_own(52, 78)
    })));
	CHECK(compose_body(&d, 7, 0, 104, 156, img) && img.scale == 1 && img.w == 104);
	Assets e;
	CHECK(e.load(make_flex(
			"bodies 7 0 2 2\n", {
										{2, 0x80, 2, 0}
    })));
	CHECK(has_body(&e, 7, 0) && !compose_body(&e, 7, 0, 104, 156, img));
	Assets empty;
	CHECK(!has_body(&empty, 7, 0) && !compose_body(&empty, 7, 0, 104, 156, img));
}

int main() {
	test_scale();
	test_packbits();
	test_assets();
	test_resample();
	test_pixel_scale();
	test_bars();
	test_faces_format();
	test_face_pass();
	test_bodies();
	if (failures) {
		std::cerr << failures << " failures\n";
		return 1;
	}
	std::cout << "hires_overlay_test: ok\n";
	return 0;
}
