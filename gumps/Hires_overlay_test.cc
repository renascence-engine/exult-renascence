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

int main() {
	test_scale();
	test_packbits();
	test_assets();
	test_resample();
	test_pixel_scale();
	test_bars();
	if (failures) {
		std::cerr << failures << " failures\n";
		return 1;
	}
	std::cout << "hires_overlay_test: ok\n";
	return 0;
}
