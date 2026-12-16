/*
 *  Tests for the high-detail world map's passes (worldmap_render.*): drawing a band of the world, the cache file,
 *  the fog mask and the view composition. No game files, no window: the scene is made here.
 *  Build and run:  make -C quests check
 */
#include "worldmap_render.h"

#include <unistd.h>

#include <algorithm>
#include <array>
#include <cstdlib>
#include <filesystem>
#include <iostream>
#include <string>
#include <vector>
static int passed = 0;
static int failed = 0;
#define CHECK(cond)                                                                    \
	do {                                                                               \
		if (cond) {                                                                    \
			passed++;                                                                  \
		} else {                                                                       \
			failed++;                                                                  \
			std::cerr << "FAIL line " << __LINE__ << ": " #cond << '\n' << std::flush; \
		}                                                                              \
	} while (0)
using namespace Wmr;

static Art_palette test_palette() {
	// 6x6x6 colour cube in 0-215, greys after it.
	Art_palette pal;
	for (int i = 0; i < 216; i++) {
		pal.rgb[i] = (uint32_t(i / 36 * 51) << 16) | (uint32_t(i / 6 % 6 * 51) << 8) | uint32_t(i % 6 * 51);
	}
	for (int i = 216; i < 224; i++) {
		const uint32_t g = uint32_t((i - 216) * 36);
		pal.rgb[i]       = (g << 16) | (g << 8) | g;
	}
	return pal;
}

static Frame solid(int colour, int w = 8, int h = 8, int xleft = 7, int yabove = 7) {
	Frame f;
	f.w      = w;
	f.h      = h;
	f.xleft  = xleft;
	f.yabove = yabove;
	f.px.assign(size_t(w) * size_t(h), uint8_t(colour));
	return f;
}

// Flat 1 (colour 36) over the first band (tile rows 0-127), flat 2 (colour 'u') in the chunk (3, 0), a post
// (shape 200, 8 x 16, colour 100) at tile (20, 5) and a lifted one (shape 201, colour 150) at (40, 5) lift 1.
static Scene make_scene(int u) {
	Scene s;
	s.flat.assign(size_t(world_tiles) * size_t(world_tiles), uint16_t(none));
	for (int ty = 0; ty < 128; ty++) {
		for (int tx = 0; tx < world_tiles; tx++) {
			s.flat[size_t(ty) * world_tiles + size_t(tx)] = uint16_t(1 * 32);
		}
	}
	for (int ty = 0; ty < 16; ty++) {
		for (int tx = 48; tx < 64; tx++) {
			s.flat[size_t(ty) * world_tiles + size_t(tx)] = uint16_t(2 * 32);
		}
	}
	s.frames[Scene::frame_key(1, 0)]   = solid(36);
	s.frames[Scene::frame_key(2, 0)]   = solid(u);
	s.frames[Scene::frame_key(200, 0)] = solid(100, 8, 16, 7, 15);
	s.frames[Scene::frame_key(201, 0)] = solid(150, 8, 16, 7, 15);
	Obj post;
	post.shape = 200;
	post.tx    = 20;
	post.ty    = 5;
	s.objs.push_back(post);
	Obj lifted;
	lifted.shape = 201;
	lifted.tx    = 40;
	lifted.ty    = 5;
	lifted.lift  = 1;
	s.objs.push_back(lifted);
	return s;
}

static void test_draw() {
	const Scene          s = make_scene(180);
	std::vector<uint8_t> canvas;
	draw_band(s, 0, 128, canvas);
	const int cw = world_tiles * draw_ppt;
	CHECK(canvas.size() == size_t(cw) * size_t(128 * draw_ppt));
	auto at = [&](int x, int y) {
		return int(canvas[size_t(y) * size_t(cw) + size_t(x)]);
	};
	CHECK(at(0, 0) == 36);
	CHECK(at(384, 0) == 180);     // The chunk (3, 0).
	CHECK(at(163, 40) == 100);    // The post: x 160-167, y 32-47.
	CHECK(at(163, 31) == 36);
	CHECK(at(168, 40) == 36);
	CHECK(at(320, 30) == 150);    // The lifted post shifts 4 pixels up and left: x 316-323, y 28-43.
	CHECK(at(324, 30) == 36);
	CHECK(at(320, 44) == 36);
	// Bands outside the flats are empty.
	draw_band(s, 128, 128, canvas);
	CHECK(std::all_of(canvas.begin(), canvas.end(), [](uint8_t c) {
		return c == 0;
	}));
	// An object in the rows below the band that reaches up into it is drawn there.
	Scene t = make_scene(180);
	Obj   tall;
	tall.shape = 200;
	tall.tx    = 12;
	tall.ty    = 130;
	tall.lift  = 15;    // 60 pixels up and left: x 36-43, y 972-987 of the band.
	t.objs.push_back(tall);
	draw_band(t, 0, 128, canvas);
	CHECK(at(40, 980) == 100);
}

class Cache_source : public Tile_source {
public:
	Cache_file&                       file;
	std::vector<std::vector<uint8_t>> keep;
	std::vector<std::array<int, 3>>   keys;

	explicit Cache_source(Cache_file& f) : file(f) {}

	const uint8_t* tile(int level, int tx, int ty) override {
		for (size_t i = 0; i < keys.size(); i++) {
			if (keys[i][0] == level && keys[i][1] == tx && keys[i][2] == ty) {
				return keep[i].empty() ? nullptr : keep[i].data();
			}
		}
		std::vector<uint8_t> t;
		if (!file.read_tile(level, tx, ty, t)) {
			t.clear();
		}
		keys.push_back({level, tx, ty});
		keep.push_back(std::move(t));
		return keep.back().empty() ? nullptr : keep.back().data();
	}
};

static std::string temp_dir() {
	const auto d = std::filesystem::temp_directory_path() / ("wmr-test-" + std::to_string(long(getpid())));
	std::filesystem::create_directories(d);
	return d.string();
}

static void test_cache_and_view() {
	const Art_palette pal   = test_palette();
	const std::string dir   = temp_dir();
	const std::string stamp = "0123456789abcdef";
	std::string       err;
	// Cancel first: no file is left behind.
	{
		const Scene s = make_scene(180);
		Progress    pr;
		pr.cancel = true;
		CHECK(!render_cache(s, pal, stamp, dir + "/c.wmc", 2, pr, err, 1));
		CHECK(!std::filesystem::exists(dir + "/c.wmc"));
		CHECK(!std::filesystem::exists(dir + "/c.wmc.tmp"));
	}
	const std::string pa = dir + "/a.wmc";
	const std::string pb = dir + "/b.wmc";
	{
		const Scene a = make_scene(180);
		const Scene b = make_scene(30);
		Progress    pr;
		CHECK(render_cache(a, pal, stamp, pa, 2, pr, err, 1));
		CHECK(pr.done == pr.total);
		CHECK(render_cache(b, pal, stamp, pb, 1, pr, err, 1));
		CHECK(!std::filesystem::exists(pa + ".tmp"));
	}
	Cache_file fa;
	Cache_file fb;
	CHECK(!fa.open(dir + "/missing.wmc", stamp));
	CHECK(!fa.open(pa, "ffffffffffffffff"));
	CHECK(fa.open(pa, stamp));
	CHECK(fa.stamp() == stamp);
	CHECK(fb.open(pb, stamp));
	CHECK(fa.palette()[100] == pal.rgb[100]);
	std::vector<uint8_t> t;
	CHECK(fa.read_tile(0, 0, 0, t));
	CHECK(t.size() == size_t(tile_px) * tile_px);
	auto px = [&](int x, int y) {
		return int(t[size_t(y) * tile_px + size_t(x)]);
	};
	CHECK(px(0, 0) == pal.nearest(pal.rgb[36]));
	CHECK(px(200, 10) == pal.nearest(pal.rgb[180]));
	CHECK(px(81, 20) == pal.nearest(pal.rgb[100]));    // The post at level 0: x 80-83, y 16-23.
	CHECK(fa.read_tile(0, 3, 1, t));                   // Still in the first band: tile row 1.
	CHECK(!fa.read_tile(0, 0, 2, t));                  // The second band was not rendered.
	CHECK(!fa.read_tile(0, 99, 0, t));
	CHECK(fa.read_tile(1, 0, 0, t));
	CHECK(px(40, 10) == pal.nearest(pal.rgb[100]));    // Level 1: x 40-41, y 8-11.
	CHECK(fa.read_tile(5, 1, 1, t));                   // The smallest level has 2 x 2 tiles (padded).
	CHECK(level_tiles(5) == 2);
	// The levels.
	CHECK(level_for_scale(1.0f) == 0);
	CHECK(level_for_scale(1.5f) == 0);
	CHECK(level_for_scale(0.5f) == 1);
	CHECK(level_for_scale(0.26f) == 1);
	CHECK(level_for_scale(0.25f) == 2);
	CHECK(level_for_scale(0.0001f) == levels - 1);
	// The fog: chunks 0-2 by 0-2 revealed; (3, 0) is not.
	std::vector<uint8_t> seen(size_t(world_chunks) * world_chunks, 0);
	for (int cy = 0; cy < 3; cy++) {
		for (int cx = 0; cx < 3; cx++) {
			seen[size_t(cy) * world_chunks + size_t(cx)] = 1;
		}
	}
	Fog_mask fog;
	fog.build(seen, 2);
	CHECK(fog.clear_at(96.0f, 96.0f) == 255);
	CHECK(fog.clear_at(200.0f, 10.0f) == 0);
	CHECK(fog.clear_at(191.5f, 191.5f) > 0);
	CHECK(fog.clear_at(191.5f, 191.5f) < 255);
	CHECK(fog.clear_at(-5.0f, -5.0f) == 0);
	CHECK(fog.chunk_revealed(2, 2) && !fog.chunk_revealed(3, 0) && !fog.chunk_revealed(-1, 0));
	// The view. Nothing of an unrevealed chunk reaches the picture: two worlds that differ only there give the same
	// pixels over it.
	View v;
	v.w = v.h = 256;
	v.scale   = 1;
	std::vector<uint8_t> oa;
	std::vector<uint8_t> ob;
	{
		Cache_source sa(fa);
		Cache_source sb(fb);
		CHECK(compose_view(sa, fa.palette(), pal, fog, v, oa) == 0);
		CHECK(compose_view(sb, fb.palette(), pal, fog, v, ob) == 0);
	}
	bool same = true;
	for (int y = 0; y < 256; y++) {
		for (int x = 0; x < 256; x++) {
			const bool unrevealed = x >= 192 || y >= 192;
			if (unrevealed && oa[size_t(y) * 256 + size_t(x)] != ob[size_t(y) * 256 + size_t(x)]) {
				same = false;
			}
		}
	}
	CHECK(same);
	CHECK(oa[size_t(96) * 256 + 96] == pal.nearest(pal.rgb[36]));
	CHECK(oa[size_t(20) * 256 + 81] == pal.nearest(pal.rgb[100]));
	CHECK(oa[size_t(10) * 256 + 200] != pal.nearest(pal.rgb[180]));    // The unrevealed chunk is mist.
	// The soft edge: the last pixels of a revealed chunk are partly mist.
	CHECK(oa[size_t(190) * 256 + 190] != pal.nearest(pal.rgb[36]));
	// Revealing everything shows the terrain over the same chunk.
	v.reveal_all = true;
	{
		Cache_source sa(fa);
		CHECK(compose_view(sa, fa.palette(), pal, fog, v, oa) == 0);
		CHECK(oa[size_t(10) * 256 + 200] == pal.nearest(pal.rgb[180]));
		// A tile the cache lacks (the second band) is mist, and is counted.
		v.y0 = 600;
		CHECK(compose_view(sa, fa.palette(), pal, fog, v, oa) > 0);
	}
	// A smaller scale reads a smaller level.
	{
		View w;
		w.w = w.h    = 64;
		w.scale      = 0.5f;
		w.reveal_all = true;
		Cache_source         sa(fa);
		std::vector<uint8_t> o;
		CHECK(compose_view(sa, fa.palette(), pal, fog, w, o) == 0);
		CHECK(o[size_t(10) * 64 + 40] == pal.nearest(pal.rgb[100]));    // Level 1 reads the post (x 80-83, y 16-23 at level 0).
	}
	// Noise is stable and in range.
	for (int i = 0; i < 200; i++) {
		const int n = cloud_noise(float(i) * 37.5f, float(i) * 11.25f);
		CHECK(n >= 0 && n <= 255);
		CHECK(n == cloud_noise(float(i) * 37.5f, float(i) * 11.25f));
	}
	std::filesystem::remove_all(dir);
}

static void test_halve() {
	const Art_palette pal = test_palette();
	// 2 x 2 of one colour is that colour; 4 pixels of colours 36 and 216+ average.
	const uint8_t same[4] = {36, 36, 36, 36};
	uint8_t       out     = 0;
	halve(same, 2, 2, 2, pal, &out, 1);
	CHECK(out == pal.nearest(pal.rgb[36]));
	const uint8_t zero[4] = {0, 0, 0, 0};
	halve(zero, 2, 2, 2, pal, &out, 1);
	CHECK(out == 0);
	const uint8_t mix[4] = {0, 0, 215, 215};    // Black and white average to grey.
	halve(mix, 2, 2, 2, pal, &out, 1);
	const uint32_t g = pal.rgb[out];
	CHECK((g >> 16 & 255) > 90 && (g >> 16 & 255) < 170);
}

int main() {
	test_draw();
	test_halve();
	test_cache_and_view();
	std::cout << "worldmap_render_test: " << passed << " passed, " << failed << " failed\n";
	return failed ? 1 : 0;
}
