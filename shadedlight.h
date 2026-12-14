/*
 *  shadedlight.h - Height-aware "shaded light" scene record.
 *
 *  Copyright (C) 2025  The Exult Team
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

/*
 *  Stage 1 of an alternative lighting renderer: while the software painter
 *  draws the world, record for every pixel it writes the height of the
 *  surface, the face it lies on and which object drew it.  Later stages
 *  light the frame from this record.
 *
 *  The buffers are plain arrays with one fixed-size element per pixel of
 *  the 8-bit draw surface (guard band included, same pitch), so they can be
 *  uploaded as textures unchanged.  Every step is a function over those
 *  buffers behind a backend switch; only the CPU backend exists so far.
 *  The tunables live in Shaded_light_params, laid out so that it can be
 *  passed to a shader as a uniform block (std140) unchanged.
 */

#ifndef SHADEDLIGHT_H
#define SHADEDLIGHT_H 1

#include "environment_core.h"
#include "gpuworld/gpuworld_core.h"
#include "lut_core.h"
#include "moons_core.h"
#include "shapeid.h"

#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <functional>
#include <iosfwd>
#include <limits>
#include <map>
#include <memory>
#include <string>
#include <type_traits>
#include <unordered_map>
#include <vector>

class Game_object;
struct Gpu_world_input;
class Image_buffer8;
class Image_window8;
class Shape_frame;
struct Shaded_weather_input;
struct Shaded_weather_set;
struct Shaded_moon_pass;
struct Shaded_cloud_map;
struct Shaded_weather_out;

// Facing values: the low 3 bits of each facing pixel.
constexpr uint8_t shaded_face_none    = 0;
constexpr uint8_t shaded_face_ground  = 1;    // Flats, terrain, 0-height objects.
constexpr uint8_t shaded_face_top     = 2;
constexpr uint8_t shaded_face_south   = 3;    // Faces +y.
constexpr uint8_t shaded_face_east    = 4;    // Faces +x.
constexpr uint8_t shaded_face_rounded = 5;    // Rounded volume: the normal is in normal_map.
constexpr uint8_t shaded_face_mask    = 0x07;
// Set when the pixel lay outside the object's projected 3D box and its face
// and height were clamped onto the box.
constexpr uint8_t shaded_face_clamped = 0x08;
// Set on a roof seam pixel merged into the slab top beside it
// (Shaded_cpu::merge_roof_seams): it lies on that plane, not in its box.
constexpr uint8_t shaded_face_merged = 0x10;

// Height units per lift in the height buffer (one screen pixel = 1/4 lift).
constexpr int shaded_height_units_per_lift = 16;
// Object ids: 0 = no object, 1..65534 = 1 + index into the object table.
constexpr uint16_t shaded_id_none     = 0;
constexpr uint16_t shaded_id_overflow = 0xffff;
// Side of the record blocks hashed for the shadow map keys, game pixels.
constexpr int shaded_record_block = 16;
// Bands of rows per light pass thread.
constexpr int shaded_bands_per_thread = 4;

enum class Shaded_view : int32_t {
	normal = 0,
	height,
	facing,
	object_id,
	light,      // Light level as a grey ramp.
	unlit,      // The frame without the light pass.
	shadow,     // Shadowed share of the light as a grey ramp.
	normals,    // Surface normal as false colour (x, y, z to red, green, blue).
	weather,    // Sky factor (grey, black under cover), fog (cyan), flash (white).
	count
};

// Light levels: 0 = black .. shaded_light_levels - 1 = full light.
constexpr int shaded_light_levels = 32;

enum class Shaded_backend : int32_t {
	cpu = 0,
	gpu = 1    // Not built yet (needs the SDL GPU device); falls back to CPU.
};

// How an object's pixels get their geometry: the object's 3D box, or a
// rounded volume fitted to the box and the art's silhouette.  The values
// are the kind column of the volumes section of shaded_light.txt.
enum class Shaded_volume : uint8_t {
	box     = 0,    // The 3D box (Shape_info dimensions).
	figure  = 1,    // Vertical capsule: people, monsters.
	round   = 2,    // Ellipsoid: bushes, rocks.
	upright = 3,    // Cylinder with a rounded top: barrels, pillars.
	tree    = 4     // Trunk capsule under a crown ellipsoid.
};

constexpr int shaded_volume_kinds = 5;

/*
 *  All tunables, in vec4-sized groups of plain 32-bit values (std140).
 */
struct alignas(16) Shaded_light_params {
	int32_t enabled      = 0;
	int32_t view         = 0;    // Shaded_view.
	int32_t backend      = 0;    // Shaded_backend.
	int32_t object_count = 0;
	// Buffer geometry: element (x, y) of the game area is at
	//   buffer_origin + y * buffer_stride + x.
	int32_t buffer_width  = 0;
	int32_t buffer_height = 0;
	int32_t buffer_stride = 0;
	int32_t buffer_origin = 0;
	// Scroll position of the recorded frame, to rebuild world positions.
	int32_t scroll_tx             = 0;    // Top-left tile.
	int32_t scroll_ty             = 0;
	int32_t scroll_px             = 0;    // Extra pixel offset (smooth scrolling).
	int32_t scroll_py             = 0;
	float   pixels_per_tile       = 8.0f;
	float   pixels_per_lift       = 4.0f;
	float   height_units_per_lift = static_cast<float>(shaded_height_units_per_lift);
	float   debug_height_range    = 16.0f;    // Lifts covered by the height ramp.
	// Global sliders (config/video/shaded_light/...), as fractions.
	float ambient      = 1.0f;
	float brightness   = 1.0f;
	float radius_scale = 1.0f;
	float softness     = 1.0f;
	// Light pass.
	int32_t light_count    = 0;
	int32_t level_count    = shaded_light_levels;
	int32_t dither         = 1;       // 4x4 ordered dither on the level.
	int32_t lit            = 0;       // Lighting active (set by the palette step).
	float   ambient_level  = 0.3f;    // Level of unlit surfaces, 0..1.
	float   facing_min     = 0.5f;    // Facing term for light at a grazing angle.
	float   tiles_per_lift = 0.5f;    // Lift height in tiles, for 3D distance.
	float   area_height    = 6.0f;    // Lifts above an area light it reaches.
	// Screen-space light bins over the game area.
	int32_t bin_size = 16;    // Pixels per side.
	int32_t bins_x   = 0;
	int32_t bins_y   = 0;
	int32_t threads  = 0;    // Threads of the light pass (0 = auto until set up).
	// Traced shadows.
	int32_t shadows           = 1;        // On.
	int32_t shadow_resolution = 2;        // Pixels per side of a screen map cell: 1, 2 or 4.
	int32_t shadow_lights     = 4;        // Lights traced per map cell, 1..16.
	int32_t shadow_steps      = 32;       // Most samples of a screen-space trace.
	float   shadow_strength   = 1.0f;     // 0 = no shadows, 1 = full.
	float   shadow_softness   = 1.0f;     // 1 = light size 0.5 tile, 0 = hard edges.
	float   shadow_bias       = 0.25f;    // Tiles skipped at the receiver.
	// Lights beyond the shadow_lights strongest at a map cell that take the
	// cheap height walk (0 = they keep 1, as before the cheap tier).
	int32_t shadow_cheap = 8;
	// Rounded volumes.  rounded = 0 gives every object its box, exactly as
	// before they were added; roof_seams only applies while rounded is on.
	int32_t rounded         = 1;
	int32_t roof_seams      = 1;
	float   rounded_profile = 1.0f;    // Reserved: bulge profile scale.
	// A light under a drawn roof does not light that roof (shaded_light_covered).
	int32_t roof_cover = 1;
	// Weather (config/video/shaded_light/weather/...).  weather = 0 lights
	// exactly as before it was added; weather_active is set per paint when
	// the light pass has weather terms to apply.
	int32_t weather           = 1;
	int32_t lightning_shadows = 1;
	int32_t precipitation     = 1;
	int32_t weather_active    = 0;
	float   cloud_shadows     = 0.4f;    // Share of the sky light a full cloud takes.
	float   cloud_softness    = 6.0f;    // Blur radius of the cloud patches, pixels.
	float   overcast_soften   = 0.5f;    // Overcast weakens and softens shadows by this.
	float   overcast          = 0.0f;    // 1 while the clock shows the overcast palette.
	float   fog_density       = 1.0f;
	float   fog_height        = 4.0f;    // Lifts.
	float   fog_distance      = 6.0f;    // Tiles.
	float   fog_clear         = 2.0f;    // Tiles round the Avatar left clear.
	float   fog_fade          = 3.0f;    // Tiles over which sky terms fade in at doorways.
	float   fog_scatter       = 1.0f;
	float   fog_variation     = 0.25f;    // Patchiness: density varies by this share with slow, large patches.
	float   fog_depth         = 0.35f;    // Share of the fog that thins with height (the rest is the same for ground and objects).
	float   fog_halo          = 0.4f;     // How much lamps thicken (and light) the fog round them.
	float   fog_near          = 0.3f;     // Share of the fog left at the Avatar's own tile (it never clears fully).
	float   fog_drift_x       = 0.0f;     // Where the patches are now, tiles (set per drift step).
	float   fog_drift_y       = 0.0f;
	float night_cap = 1.0f;    // How far the night palette's bright colours (water, pale stone) are held to the ambient level: 0 =
							   // as the game's palette, 1 = fully.
	float fog_pad = 0.0f;      // Keeps the struct's 16-byte layout.
	float fog_mix = 0.0f;
	// Night tint: 0 = the game's own NIGHT colours, 0.5 = neutral grey, 1 = cool
	// blue.  Only the unlit (ambient) colours change; lamp and fire light stays.
	float   night_tint = 0.0f;
	int32_t fog        = 0;
	float   avatar_x = 0.0f, avatar_y = 0.0f, avatar_z = 0.0f;
	int32_t cloud_count = 0;
	float   flash       = 0.0f;
	float   flash_x = 0.0f, flash_y = 0.0f, flash_z = 0.0f;
	float   flash_reserved[3] = {0.0f, 0.0f, 0.0f};
	// Sun and daylight (config/video/shaded_light/sun/...).  sun = 0 lights
	// exactly as before it was added; sun_active is set per paint (the sun
	// is up, outside a dungeon).  The sun's direction (towards it, tiles,
	// tiles, lifts per tile of path) and the rest are worked out once per
	// game minute.
	int32_t sun        = 1;
	int32_t sun_active = 0;
	int32_t sun_pad[2] = {0, 0};
	float   sun_shade  = 0.22f;    // Light a full shadow takes from the day's.
	float   sun_indoor = 0.18f;    // Light a room with no daylight loses.
	float   sun_face   = 0.5f;     // Share of the shade a face turned from the sun takes.
	float   sun_beams  = 1.0f;     // Strength of the sun through openings.
	float   sun_x = 0.0f, sun_y = 0.0f, sun_z = 1.0f;
	float   sun_k     = 0.0f;    // Strength now: time of day, fog, overcast.
	float   sun_fade  = 0.0f;    // 0 at night .. 1 in full day.
	float   sun_slope = 1.0f;    // Lifts the sun's ray climbs per tile.
	float   sun_soft  = 0.5f;    // Penumbra, tiles.
	float   day_reach = 5.0f;    // Tiles daylight spreads into a room.
};

static_assert(sizeof(Shaded_light_params) % 16 == 0);
static_assert(offsetof(Shaded_light_params, weather) % 16 == 0);
static_assert(offsetof(Shaded_light_params, sun) % 16 == 0);
static_assert(std::is_trivially_copyable_v<Shaded_light_params> && std::is_standard_layout_v<Shaded_light_params>);

/*
 *  One painted object, as uploaded to a storage buffer later.
 */
struct Shaded_object_record {
	int32_t tx, ty, tz;                // Tile (SE bottom corner of the box).
	int32_t xtiles, ytiles, ztiles;    // 3D box (ztiles in lifts).
	int32_t shape, frame;
};

static_assert(sizeof(Shaded_object_record) == 32);

/*
 *  The rounded volume fitted to one painted object, for the shadow trace;
 *  one per object record (std430).  kind 0 (box): the record's box is used
 *  and the rest is 0.  Otherwise an ellipsoid at centre with radius (the
 *  crown for a tree), and for a tree also a vertical trunk capsule of
 *  trunk_radius under the same x, y, from the ground up to trunk_top.
 */
struct Shaded_object_volume {
	float   centre[3]    = {0.0f, 0.0f, 0.0f};    // World tiles, tiles, lifts.
	float   radius[3]    = {0.0f, 0.0f, 0.0f};    // Tiles (z radius in tiles too).
	float   trunk_radius = 0.0f;                  // Tiles; 0 = none.
	float   trunk_top    = 0.0f;                  // Lifts.
	int32_t kind         = 0;                     // Shaded_volume.
	int32_t pad[3]       = {0, 0, 0};
};

static_assert(sizeof(Shaded_object_volume) == 48);
static_assert(std::is_trivially_copyable_v<Shaded_object_volume> && std::is_standard_layout_v<Shaded_object_volume>);

// Object flags (Shaded_scene_buffers::object_flags).
constexpr uint8_t shaded_object_rounded = 1;    // Has a rounded volume.
constexpr uint8_t shaded_object_roof    = 2;    // A slab: occludes, a grid roof shape, or one lift high.

// Light flags (Shaded_light_record::flags).  Area and off are also the
// flags column of shaded_light.txt, and so is a glow, as shaded_row_glow.
constexpr int32_t shaded_light_area    = 1;    // Even light, horizontal distance.
constexpr int32_t shaded_light_off     = 2;    // Gives no shaded light.
constexpr int32_t shaded_light_carried = 4;    // Readied by a party member.
// A glow: a round pool that no shadow blocks (magic items, moongates).
constexpr int32_t shaded_light_glow = 32;
// The glow flag in the flags column of shaded_light.txt.
constexpr int32_t shaded_row_glow = 4;
// Flags column of shaded_light.txt: the object's own art is not drawn while
// shaded light relights the world (a sprite that stood in for a light pool).
constexpr int32_t shaded_row_hidden = 8;
// Flags column of shaded_light.txt: the soft falloff curve
// (Shaded_soft_falloff), as shaded_light_soft on the light.
constexpr int32_t shaded_row_soft = 16;
// Under a roof that is drawn (set per paint from the grid, never in the
// table): the light does not light that roof's own pixels.
constexpr int32_t shaded_light_covered = 16;
// Reserved for the sun and moon (never set yet): x, y and z then hold the
// direction towards the light, in tiles, tiles and lifts per unit.
constexpr int32_t shaded_light_directional = 8;
// Moved out of the wall it was mounted in (set per paint, never in the table):
// the grid then traces to the light as it is, without its object's box.
constexpr int32_t shaded_light_mounted = 64;
// Falls off by Shaded_soft_falloff, not Shaded_falloff (shaded_row_soft).
constexpr int32_t shaded_light_soft = 128;
// The colour of a light without its own (shaded_light.txt's 255/214/170).
constexpr uint32_t shaded_default_tint = 0xffd6aau;
// Most lights in one paint.
constexpr int shaded_max_lights = 256;
// Objects drawn over a carried light's bearer that it does not light
// (Shaded_light::find_covers), per light; unused slots are shaded_id_none.
constexpr int shaded_light_covers = 4;

/*
 *  One light of the current paint, as uploaded to a storage buffer later
 *  (std430).  The sliders are not applied: radius and intensity are the
 *  table row's.
 */
struct Shaded_light_record {
	float   x, y, z;             // World position: tiles, tiles, lifts.
	float   radius;              // In tiles.
	float   red, green, blue;    // 0..1.
	float   intensity;           // Row brightness / 100 (1 = a torch).
	int32_t flags;               // shaded_light_*.
	int32_t object_id;           // Record id of the self-lit object (0 = none).
	int32_t shape, frame;        // Of the light object.
};

static_assert(sizeof(Shaded_light_record) == 48);
static_assert(std::is_trivially_copyable_v<Shaded_light_record> && std::is_standard_layout_v<Shaded_light_record>);

/*
 *  A world point: tiles, tiles, lifts.
 */
struct Shaded_point {
	float x, y, z;
};

// Shortest way round the wrapped world for a difference of two positions
// in [0, c_num_tiles) plus a screen or two.
constexpr float Shaded_wrap_delta(float d) {
	const auto tiles = static_cast<float>(c_num_tiles);
	if (d > tiles * 0.5f) {
		return d - tiles;
	}
	if (d < -tiles * 0.5f) {
		return d + tiles;
	}
	return d;
}

/*
 *  Where the shadow traces from p end: a point light's position, in p's
 *  frame of the wrapped world; for a directional light (sun, moon) a point
 *  64 units along its direction, to be gated by Shaded_grid open_to_sky.
 */
constexpr Shaded_point Shaded_shadow_target(const Shaded_light_record& l, const Shaded_point& p) {
	switch (l.flags & shaded_light_directional) {
	case shaded_light_directional:
		return Shaded_point{p.x + l.x * 64.0f, p.y + l.y * 64.0f, p.z + l.z * 64.0f};
	default:
		return Shaded_point{p.x + Shaded_wrap_delta(l.x - p.x), p.y + Shaded_wrap_delta(l.y - p.y), l.z};
	}
}

/*
 *  One row of shaded_light.txt.
 */
struct Shaded_light_entry {
	int radius;              // Tiles.
	int brightness;          // Percent; 100 = a torch.
	int red, green, blue;    // 0-255.
	int height;              // Lifts above the base; -1 = top of the 3D box.
	int flags;               // shaded_light_area, shaded_light_off, shaded_row_glow.
};

/*
 *  The rows the light spells get without a magic section.
 */
// Light spells in the magic section: Light and Great Light.
constexpr int shaded_magic_kinds = 2;

constexpr Shaded_light_entry Shaded_default_magic(int kind) {
	return kind == 0 ? Shaded_light_entry{6, 140, 217, 235, 255, -1, 0} : Shaded_light_entry{12, 180, 217, 235, 255, -1, 0};
}

/*
 *  The row a light without its own row gets, from its light_data
 *  brightness b (candle 1, torch 5, lamp 7).
 */
constexpr Shaded_light_entry Shaded_default_light(int b) {
	return Shaded_light_entry{3 + b, 50 + 10 * b, 255, 214, 170, -1, 0};
}

// A field of a lights row left blank: it takes the value
// Shaded_default_light gives for the light's own light_data brightness.
constexpr int shaded_light_inherit = std::numeric_limits<int>::min();

// The row for a light of light_data brightness b: row's fields, with the
// blank ones from the formula, clamped as the reader clamps them.
constexpr Shaded_light_entry Shaded_resolve_light(const Shaded_light_entry& row, const Shaded_light_entry& def) {
	auto pick = [](int v, int d) {
		return v == shaded_light_inherit ? d : v;
	};
	return Shaded_light_entry{pick(row.radius, def.radius), pick(row.brightness, def.brightness),
							  pick(row.red, def.red),       pick(row.green, def.green),
							  pick(row.blue, def.blue),     pick(row.height, def.height),
							  pick(row.flags, def.flags)};
}

constexpr Shaded_light_entry Shaded_resolve_light(const Shaded_light_entry& row, int b) {
	return Shaded_resolve_light(row, Shaded_default_light(b));
}

/*
 *  The row a glow gets for its blank fields: a cool pool of a few tiles at
 *  the object's top, with no light_data brightness behind it.
 */
constexpr Shaded_light_entry Shaded_default_glow() {
	return Shaded_light_entry{5, 90, 150, 190, 255, -1, shaded_row_glow};
}
// Where a light's row came from.
enum class Shaded_light_row : uint8_t {
	exact,       // Table row for the shape and frame.
	wildcard,    // Table row for the shape, frame -1.
	formula      // No row: Shaded_default_light.
};

/*
 *  A rectangle in game-area pixels.
 */
struct Shaded_rect {
	int x = 0, y = 0, w = 0, h = 0;
};

/*
 *  The scene record.
 */
struct Shaded_scene_buffers {
	int                   width  = 0;    // Of the draw surface.
	int                   height = 0;
	int                   stride = 0;       // Elements per row.
	int                   origin = 0;       // Index of game pixel (0, 0).
	std::vector<uint16_t> height_map;       // 1/16 lift above lift 0.
	std::vector<uint8_t>  facing_map;       // shaded_face_* (+ clamped, merged bits).
	std::vector<uint16_t> object_ids;       // shaded_id_*.
	std::vector<uint8_t>  light_levels;     // 0..level_count - 1.
	std::vector<uint8_t>  shadow_levels;    // 255 * shadowed / unshadowed light.
	// Weather outputs and inputs, GPU format R8: sky factor (0 = covered,
	// else 1 + 254 * factor), fog code, flash level, and 1 where a rain
	// or snow drop was painted.
	std::vector<uint8_t> sky_levels;
	std::vector<uint8_t> fog_codes;
	// The fog's amount and the light on it, 0..255, for the colour pass (the
	// codes above are the 3-bit forms of the 8-bit path).
	std::vector<uint8_t> fog_amount;
	std::vector<uint8_t> fog_light;
	// How much of the sun's light reaches each pixel, 0 (shade) to 255 (sun): where the sun's colour goes.
	std::vector<uint8_t> sun_levels;
	std::vector<uint8_t> flash_levels;
	std::vector<uint8_t> particle_mask;
	// Octahedral unit normal (Shaded_encode_normal), where facing is
	// shaded_face_rounded; 0 elsewhere.  GPU format RG8_SNORM.
	std::vector<uint16_t> normal_map;
	// Mean lamp colour per pixel (0x00rrggbb), for the full-colour overlay.
	std::vector<uint32_t>             light_tint;
	std::vector<Shaded_object_record> objects;
	std::vector<uint8_t>              object_opacity;    // Per object: screen-space shadow opacity.
	std::vector<Shaded_object_volume> object_volumes;    // Per object: fitted rounded volume.
	std::vector<uint8_t>              object_flags;      // Per object: shaded_object_*.
	// Light bins: the lights reaching bin b are
	// bin_lights[bin_offsets[b] .. bin_offsets[b + 1]).
	std::vector<uint32_t> bin_offsets;
	std::vector<uint16_t> bin_lights;
	// Game-area rectangle the buffers cover.
	Shaded_rect bounds() const;

	int index(int x, int y) const {
		return origin + y * stride + x;
	}
};

/*
 *  Where a pixel lands on an object's box.
 */
struct Shaded_box_hit {
	uint8_t facing;    // Face, maybe with shaded_face_clamped.
	int     dz_px;     // Height above the box bottom, in pixels (0..hpx).
};

/*
 *  Classify a pixel against a box projected by Exult's view: one tile is
 *  8 px, one lift moves 4 px up and 4 px left.  (u, v) is the pixel minus
 *  the box's origin pixel (its SE bottom corner, from get_shape_location),
 *  so the box footprint is u in (-xpx, 0], v in (-ypx, 0].  xpx, ypx and
 *  hpx are the box size in pixels (xtiles * 8, ytiles * 8, ztiles * 4).
 *  The view ray moves +1 px in world x, y and height per pixel of depth, so
 *  the top is met first, then the east face (u >= v) or the south face.
 *  Mirrored (bit 5) frames need nothing extra: Shape_info already swaps
 *  their x and y sizes, which swaps the faces.
 */
constexpr Shaded_box_hit Shaded_classify_box(int u, int v, int xpx, int ypx, int hpx) {
	auto in_range = [](int val, int size) {
		return val > -size && val <= 0;
	};
	if (hpx <= 0) {    // Flat: everything is ground.
		const bool inside = in_range(u, xpx) && in_range(v, ypx);
		return {static_cast<uint8_t>(shaded_face_ground | (inside ? 0 : shaded_face_clamped)), 0};
	}
	if (in_range(u + hpx, xpx) && in_range(v + hpx, ypx)) {
		return {shaded_face_top, hpx};
	}
	const bool    east   = u >= v;
	const uint8_t face   = east ? shaded_face_east : shaded_face_south;
	int           dz     = east ? -u : -v;
	bool          inside = east ? in_range(v - u, ypx) : in_range(u - v, xpx);
	if (dz < 0 || dz > hpx) {
		inside = false;
		dz     = dz < 0 ? 0 : hpx;
	}
	return {static_cast<uint8_t>(face | (inside ? 0 : shaded_face_clamped)), dz};
}

/*
 *  Record n pixels of one row of a box object, the first at u0 from the box's origin pixel, the row at v: what
 *  Shaded_classify_box gives each pixel, written in runs (height = base + dz * 4 height units, capped at 0xffff,
 *  the face, the object id).  record_spans calls it for the opaque runs of a shape, which are most of what it writes.
 */
inline void Shaded_record_box_row(
		int u0, int n, int v, int xpx, int ypx, int hpx, int base_height, uint16_t id, uint16_t* height, uint8_t* facing,
		uint16_t* ids) {
	constexpr int unit     = shaded_height_units_per_lift / 4;
	auto          in_range = [](int val, int size) {
        return val > -size && val <= 0;
	};
	auto height_of = [&](int dz) {
		return static_cast<uint16_t>(std::min(base_height + dz * unit, 0xffff));
	};
	std::fill_n(ids, n, id);
	// Runs of [a, b) pixels (indexes into the row) with one face and one dz.
	auto fill = [&](int a, int b, uint8_t face, int dz) {
		if (a < b) {
			std::fill(height + a, height + b, height_of(dz));
			std::memset(facing + a, face, static_cast<size_t>(b - a));
		}
	};
	if (hpx <= 0) {    // Flat: everything is ground; inside is the footprint.
		const int in0 = v > -ypx && v <= 0 ? std::clamp(-xpx + 1 - u0, 0, n) : n;    // First pixel with u > -xpx.
		const int in1 = v > -ypx && v <= 0 ? std::clamp(1 - u0, 0, n) : n;           // First pixel with u > 0.
		fill(0, in0, shaded_face_ground | shaded_face_clamped, 0);
		fill(in0, in1, shaded_face_ground, 0);
		fill(in1, n, shaded_face_ground | shaded_face_clamped, 0);
		return;
	}
	// The top: u + hpx in (-xpx, 0] on a row where v + hpx is in (-ypx, 0].
	const bool top_row = in_range(v + hpx, ypx);
	const int  t0      = top_row ? std::clamp(-xpx - hpx + 1 - u0, 0, n) : n;    // First top pixel.
	const int  t1      = top_row ? std::clamp(-hpx + 1 - u0, t0, n) : n;         // One past the last.
	// Side faces over [a, b): south where u < v, east from u = v.
	auto sides = [&](int a, int b) {
		if (a >= b) {
			return;
		}
		const int split = std::clamp(v - u0, a, b);    // First east pixel.
		// South: dz = -v for the whole run; inside where u - v is in (-xpx, 0] and dz is in 0..hpx.
		{
			const int  dz       = -v;
			const bool dz_ok    = dz >= 0 && dz <= hpx;
			const int  clamp_dz = dz < 0 ? 0 : (dz > hpx ? hpx : dz);
			// Pixels with u - v > -xpx, i.e. from index v - xpx + 1 - u0.
			const int in0 = dz_ok ? std::clamp(v - xpx + 1 - u0, a, split) : split;
			fill(a, in0, shaded_face_south | shaded_face_clamped, clamp_dz);
			fill(in0, split, shaded_face_south, clamp_dz);
		}
		// East: dz = -u; inside where v - u is in (-ypx, 0] and dz is in 0..hpx.
		for (int i = split; i < b; i++) {
			const int  u      = u0 + i;
			const int  dz     = -u;
			const bool inside = in_range(v - u, ypx) && dz >= 0 && dz <= hpx;
			const int  cdz    = dz < 0 ? 0 : (dz > hpx ? hpx : dz);
			height[i]         = height_of(cdz);
			facing[i]         = static_cast<uint8_t>(shaded_face_east | (inside ? 0 : shaded_face_clamped));
		}
	};
	sides(0, t0);
	fill(t0, t1, shaded_face_top, hpx);
	sides(t1, n);
}

/*
 *  Light falloff over t = d^2 / R^2: 1 at the light, 0 from the radius on.
 */
constexpr float Shaded_falloff(float t) {
	if (t >= 1.0f) {
		return 0.0f;
	}
	const float u = 1.0f - t;
	return u * u;
}

/*
 *  The soft falloff over t = d^2 / R^2, for a light whose row sets
 *  shaded_row_soft: a bright core that eases off like inverse square, then
 *  fades smoothly to 0 at the radius.  1 at the light, as Shaded_falloff.
 */
constexpr float Shaded_soft_falloff(float t) {
	if (t >= 1.0f) {
		return 0.0f;
	}
	const float u = 1.0f - t;
	return u * u * u / (1.0f + 6.0f * t);
}

/*
 *  The falloff of light l over t = d^2 / R^2.
 */
constexpr float Shaded_light_falloff(const Shaded_light_record& l, float t) {
	return (l.flags & shaded_light_soft) ? Shaded_soft_falloff(t) : Shaded_falloff(t);
}

/*
 *  4x4 ordered dither threshold in (0, 1) for a world pixel.
 */
constexpr float Shaded_bayer4(int x, int y) {
	constexpr int order[16] = {0, 8, 2, 10, 12, 4, 14, 6, 3, 11, 1, 9, 15, 7, 13, 5};
	return (static_cast<float>(order[((y & 3) << 2) | (x & 3)]) + 0.5f) / 16.0f;
}

/*
 *  Surface normal of a face, in world axes (x east, y south, z up).  Tops,
 *  ground and rounded surfaces face up.
 */
struct Shaded_normal {
	int x, y, z;
};

constexpr Shaded_normal Shaded_face_normal(uint8_t facing) {
	switch (facing & shaded_face_mask) {
	case shaded_face_south:
		return Shaded_normal{0, 1, 0};
	case shaded_face_east:
		return Shaded_normal{1, 0, 0};
	default:
		return Shaded_normal{0, 0, 1};
	}
}

// Whether a face can see a light at (dx, dy, dz) from it.
constexpr bool Shaded_faces_light(uint8_t facing, float dx, float dy, float dz) {
	const Shaded_normal n = Shaded_face_normal(facing);
	return static_cast<float>(n.x) * dx + static_cast<float>(n.y) * dy + static_cast<float>(n.z) * dz > 0.0f;
}

// Square root usable in constant expressions (Newton's method there,
// std::sqrt at run time).
constexpr float Shaded_sqrt(float x) {
	if (__builtin_is_constant_evaluated()) {
		if (x <= 0.0f) {
			return 0.0f;
		}
		float r = x > 1.0f ? x : 1.0f;
		for (int i = 0; i < 40; i++) {
			r = 0.5f * (r + x / r);
		}
		return r;
	}
	return std::sqrt(x);
}

/*
 *  Compact unit normals (Shaded_scene_buffers::normal_map): octahedral,
 *  low byte x and high byte y, each a signed byte read as value / 127
 *  (GPU RG8_SNORM).  Decode: n = (x, y, 1 - |x| - |y|); if n.z < 0, then
 *  (x, y) = ((1 - |y|) * sign(x), (1 - |x|) * sign(y)); normalise.
 */
constexpr int8_t Shaded_snorm8(float v) {
	const float c = v < -1.0f ? -1.0f : (v > 1.0f ? 1.0f : v);
	const float s = c * 127.0f;
	return static_cast<int8_t>(s < 0.0f ? s - 0.5f : s + 0.5f);
}

constexpr uint16_t Shaded_encode_normal(float x, float y, float z) {
	const float ax  = x < 0.0f ? -x : x;
	const float ay  = y < 0.0f ? -y : y;
	const float az  = z < 0.0f ? -z : z;
	const float sum = ax + ay + az;
	if (sum <= 0.0f) {
		return Shaded_encode_normal(0.0f, 0.0f, 1.0f);
	}
	float px = x / sum;
	float py = y / sum;
	if (z < 0.0f) {
		const float qx = (1.0f - (py < 0.0f ? -py : py)) * (px < 0.0f ? -1.0f : 1.0f);
		const float qy = (1.0f - (px < 0.0f ? -px : px)) * (py < 0.0f ? -1.0f : 1.0f);
		px             = qx;
		py             = qy;
	}
	const auto lo = static_cast<uint8_t>(Shaded_snorm8(px));
	const auto hi = static_cast<uint8_t>(Shaded_snorm8(py));
	return static_cast<uint16_t>(lo | (hi << 8));
}

/*
 *  A surface normal in world axes (x east, y south, z up), unit length.
 */
struct Shaded_normalf {
	float x, y, z;
};

constexpr Shaded_normalf Shaded_decode_normal(uint16_t code) {
	const float x  = static_cast<float>(static_cast<int8_t>(code & 0xff)) / 127.0f;
	const float y  = static_cast<float>(static_cast<int8_t>(code >> 8)) / 127.0f;
	const float ax = x < 0.0f ? -x : x;
	const float ay = y < 0.0f ? -y : y;
	float       nx = x;
	float       ny = y;
	const float nz = 1.0f - ax - ay;
	if (nz < 0.0f) {
		nx = (1.0f - ay) * (x < 0.0f ? -1.0f : 1.0f);
		ny = (1.0f - ax) * (y < 0.0f ? -1.0f : 1.0f);
	}
	const float len = Shaded_sqrt(nx * nx + ny * ny + nz * nz);
	if (len <= 0.0f) {
		return Shaded_normalf{0.0f, 0.0f, 1.0f};
	}
	return Shaded_normalf{nx / len, ny / len, nz / len};
}

/*
 *  Signed distance in tiles (negative inside) from q to a fitted rounded
 *  volume, q relative to v.centre with its z already in tiles: iq's
 *  ellipsoid bound k0 * (k0 - 1) / k1, and for a tree the nearer of that
 *  crown and the trunk capsule.
 */
constexpr float Shaded_rounded_sd(const float q[3], const Shaded_object_volume& v, float tiles_per_lift) {
	float k0   = 0.0f;
	float k1   = 0.0f;
	float rmin = 1e30f;
	for (int i = 0; i < 3; i++) {
		const float r = v.radius[i] > 1.0f / 64.0f ? v.radius[i] : 1.0f / 64.0f;
		k0 += (q[i] / r) * (q[i] / r);
		k1 += (q[i] / (r * r)) * (q[i] / (r * r));
		rmin = r < rmin ? r : rmin;
	}
	k0       = Shaded_sqrt(k0);
	k1       = Shaded_sqrt(k1);
	float sd = k1 > 1e-9f ? k0 * (k0 - 1.0f) / k1 : -rmin;
	if (v.kind == static_cast<int32_t>(Shaded_volume::tree) && v.trunk_radius > 0.0f) {
		// Trunk: the vertical axis through the centre, up to trunk_top.
		const float top   = (v.trunk_top - v.centre[2]) * tiles_per_lift;
		const float above = q[2] > top ? q[2] - top : 0.0f;
		const float trunk = Shaded_sqrt(q[0] * q[0] + q[1] * q[1] + above * above) - v.trunk_radius;
		sd                = trunk < sd ? trunk : sd;
	}
	return sd;
}

// The normal the lighting uses at buffer index idx with face face (the
// facing value masked): the stored normal for rounded pixels, else the
// face's (0/1 valued, so box faces light exactly as with integers).
inline Shaded_normalf Shaded_pixel_normal(const Shaded_scene_buffers& buf, int idx, uint8_t face) {
	if (face == shaded_face_rounded) {
		return Shaded_decode_normal(buf.normal_map[idx]);
	}
	const Shaded_normal n = Shaded_face_normal(face);
	return Shaded_normalf{static_cast<float>(n.x), static_cast<float>(n.y), static_cast<float>(n.z)};
}

/*
 *  Colour ramp of the remap tables: the palettes it passes through, each at
 *  its light level (0 = black, 1 = DAY).
 */
struct Shaded_ramp {
	constexpr static int black   = -1;    // Palette code of the black stop.
	constexpr static int ambient = -2;    // Palette code of the ambient stop.
	int                  count   = 0;
	int                  palette[6]{};    // palettes.flx number, black or ambient.
	float                level[6]{};
};

// Remap tables: shaded_light_levels rows of 256 palette indices.
constexpr int shaded_remap_size = shaded_light_levels * 256;
// Last palette index the remap relights; 0xe0 on are the cycling colours.
constexpr int shaded_last_lit_index = 0xdf;
// Night tint weight: full at an ambient luminance (relative to DAY) of
// night_y or below, none at dusk_y or above.
constexpr float shaded_night_tint_night_y = 0.50f;
constexpr float shaded_night_tint_dusk_y  = 0.72f;

// The cycling ranges flames, embers and lava are drawn with (gamewin.cc
// rotates 0xe8-0xef, 0xf8-0xfb and 0xfc-0xfe).  The night palettes turn
// them green, and Exult only ever showed them through a light palette at
// night, since a flame in view is a light.  B' takes them from the first
// light stop above ambient.  The water and magic ranges (0xe0-0xe7,
// 0xf0-0xf7) keep the ambient colours.
constexpr bool Shaded_glow_index(int i) {
	return (i >= 0xe8 && i <= 0xef) || (i >= 0xf8 && i <= 0xfe);
}

// The water range (0xe0-0xe7) is relit too, but stays in the palette's
// cycling entries so the animation keeps running: the displayed palette
// carries its night colours (Water_night_colours) and the colour overlay
// lights it like the rest.
constexpr bool Shaded_water_index(int i) {
	return i >= 0xe0 && i <= 0xe7;
}

// A palette index the light changes: the relit range and the water.
constexpr bool Shaded_relit_index(int i) {
	return i >= 1 && (i <= shaded_last_lit_index || Shaded_water_index(i));
}

// Reference palettes of the ramp, in Shaded_cpu::build_remap's refs order.
constexpr int shaded_ref_palettes[4] = {0, 7, 11, 12};    // DAY, CANDLE, SINGLE_LIGHT, MANY_LIGHTS.

/*
 *  Relative luminance of a 6-bit colour, times 1000.
 */
constexpr int Shaded_luminance(int r, int g, int b) {
	return 299 * r + 587 * g + 114 * b;
}

/*
 *  What the per-pixel steps need to know about the object being painted.
 */
struct Shaded_object_context {
	int           ox = 0, oy = 0;    // Origin pixel of the box.
	int           xpx = 0, ypx = 0, hpx = 0;
	int           base_height = 0;    // Box bottom, in height units.
	uint16_t      id          = shaded_id_none;
	Shaded_volume volume      = Shaded_volume::box;
	// Rounded volumes: the vertical axis through the footprint centre, at
	// the box bottom, in pixels from (ox, oy).
	float ax_px = 0.0f, ay_px = 0.0f;
};

/*
 *  Where a rounded volume's pixels lie, in world pixels from the axis at
 *  the box bottom (a east, b south, z up), for fitting its shadow volume.
 *  Body is everything but a tree's crown.
 */
struct Shaded_rounded_extent {
	struct Range {
		float lo[3] = {1e30f, 1e30f, 1e30f};
		float hi[3] = {-1e30f, -1e30f, -1e30f};

		bool empty() const {
			return lo[0] > hi[0];
		}

		void add(float a, float b, float z) {
			const float p[3] = {a, b, z};
			for (int i = 0; i < 3; i++) {
				lo[i] = p[i] < lo[i] ? p[i] : lo[i];
				hi[i] = p[i] > hi[i] ? p[i] : hi[i];
			}
		}

		void add(const Range& r, float da, float db) {
			if (!r.empty()) {
				add(r.lo[0] + da, r.lo[1] + db, r.lo[2]);
				add(r.hi[0] + da, r.hi[1] + db, r.hi[2]);
			}
		}
	};

	Range body;
	Range crown;
	float trunk_radius = 0.0f;    // Pixels; trees.
};

/*
 *  A rounded volume's geometry for one frame, as offsets from the art's
 *  top-left pixel (mask pixel (x, y) is screen pixel (xoff - xleft + x,
 *  yoff - yabove + y)): per opaque pixel its height above the box bottom
 *  (height units) and its normal; z_units 0xffff = not part of the art.
 */
struct Shaded_silhouette {
	int                   xleft = 0, yabove = 0, w = 0, h = 0;
	std::vector<uint16_t> z_units;
	std::vector<uint16_t> normal;
	Shaded_rounded_extent extent;    // Relative to the axis of the shape's own origin.
};

/*
 *  Game pixel coordinate (x, or y) of a world x (or y) at z lifts, and
 *  back: one tile is ppt pixels, one lift moves ppl pixels up and left.
 *  Unproject is Shaded_light::world_position; project is its inverse.
 */
constexpr float Shaded_project(float w, float z, int scroll_tile, int scroll_px, float ppt, float ppl) {
	return (w - static_cast<float>(scroll_tile)) * ppt - static_cast<float>(scroll_px) - z * ppl - 0.5f;
}

constexpr float Shaded_unproject(int pixel, float z, int scroll_tile, int scroll_px, float ppt, float ppl) {
	return static_cast<float>(scroll_tile) + (static_cast<float>(pixel + scroll_px) + 0.5f + z * ppl) / ppt;
}

/*
 *  Signed distance from a point to a box, in two parts: the squared
 *  distance outside it (0 inside) and, inside, minus the distance to the
 *  nearest face (0 outside).  The distance is sqrt(outside2) or inside.
 */
struct Shaded_box_distance {
	float outside2;
	float inside;
};

constexpr Shaded_box_distance Shaded_box_sd(const float q[3], const float lo[3], const float hi[3]) {
	float outside2 = 0.0f;
	float inside   = -1e30f;
	for (int i = 0; i < 3; i++) {
		const float below = lo[i] - q[i];
		const float above = q[i] - hi[i];
		const float d     = below > above ? below : above;
		if (d > 0.0f) {
			outside2 += d * d;
		}
		inside = d > inside ? d : inside;
	}
	return Shaded_box_distance{outside2, outside2 > 0.0f ? 0.0f : inside};
}

/*
 *  Share of a soft light seen past an edge sd tiles away (negative:
 *  inside the occluder) by a cone cone tiles wide there.
 */
constexpr float Shaded_cone_visibility(float sd, float cone, bool hard) {
	if (hard) {
		return sd > 0.0f ? 1.0f : 0.0f;
	}
	const float c = cone > 1.0f / 16.0f ? cone : 1.0f / 16.0f;
	const float v = 0.5f + sd / (2.0f * c);
	return v < 0.0f ? 0.0f : (v > 1.0f ? 1.0f : v);
}

/*
 *  The 3D box of a light's own object (world tiles, tiles, lifts), which
 *  must not shadow its light in the grid.  valid = 0: none (carried).
 */
struct Shaded_light_box {
	float   lo[3] = {0.0f, 0.0f, 0.0f};
	float   hi[3] = {0.0f, 0.0f, 0.0f};
	int32_t valid = 0;
	int32_t pad   = 0;
};

/*
 *  End of a grid ray from p towards t that stops just before the ray
 *  enters box [lo, hi] (in p's frame): margin past the entry face, along
 *  the entry axis.  t when the ray misses the box; p when p is inside.
 */
constexpr Shaded_point Shaded_clip_to_box(
		const Shaded_point& p, const Shaded_point& t, const float lo[3], const float hi[3], float margin) {
	const float a[3]  = {p.x, p.y, p.z};
	const float d[3]  = {t.x - p.x, t.y - p.y, t.z - p.z};
	float       enter = 0.0f;
	float       leave = 1.0f;
	int         axis  = -1;
	for (int i = 0; i < 3; i++) {
		if (d[i] == 0.0f) {
			if (a[i] < lo[i] || a[i] > hi[i]) {
				return t;
			}
			continue;
		}
		float t0 = (lo[i] - a[i]) / d[i];
		float t1 = (hi[i] - a[i]) / d[i];
		if (t0 > t1) {
			const float s = t0;
			t0            = t1;
			t1            = s;
		}
		if (t0 > enter) {
			enter = t0;
			axis  = i;
		}
		leave = t1 < leave ? t1 : leave;
	}
	if (enter > leave) {
		return t;    // Misses the box.
	}
	if (axis < 0) {
		return p;    // Starts inside.
	}
	const float back = margin / (d[axis] < 0.0f ? -d[axis] : d[axis]);
	const float s    = enter - back > 0.0f ? enter - back : 0.0f;
	return Shaded_point{p.x + d[0] * s, p.y + d[1] * s, p.z + d[2] * s};
}

// Grid field values: transmittance * shaded_field_scale, or solid.
constexpr uint8_t shaded_field_scale = 254;
constexpr uint8_t shaded_field_solid = 255;

/*
 *  Trilinear blend of 8 grid field values (index bit 0 = x + 1, bit 1 =
 *  y + 1, bit 2 = z + 1) at (fx, fy, fz) in [0, 1], leaving solid cells
 *  out and renormalising: light does not leak along the inside of walls.
 *  All solid gives 1.
 */
constexpr float Shaded_solid_trilinear(const uint8_t v[8], float fx, float fy, float fz) {
	float wsum = 0.0f;
	float vsum = 0.0f;
	for (int i = 0; i < 8; i++) {
		if (v[i] == shaded_field_solid) {
			continue;
		}
		const float w = ((i & 1) ? fx : 1.0f - fx) * ((i & 2) ? fy : 1.0f - fy) * ((i & 4) ? fz : 1.0f - fz);
		wsum += w;
		vsum += w * static_cast<float>(v[i]);
	}
	if (wsum <= 1e-6f) {
		return 1.0f;
	}
	return vsum / (wsum * static_cast<float>(shaded_field_scale));
}

/*
 *  The traced shadows of one paint, as plain data.  Screen maps hold the
 *  screen-space transmittance Ts (times the grid's when traced by rays)
 *  of one light at one receiver per resolution x resolution block: cell
 *  (cx, cy) is game pixel (cx * res + res / 2, cy * res + res / 2), value
 *  Ts * 255.  Grid fields hold the grid transmittance Tg at the centres
 *  of the grid cells around one light (shaded_field_*), index
 *  (z * h + y) * w + x from grid-local cell (x, y, z) of the box.
 */
struct Shaded_shadow_map {
	int32_t  x = 0, y = 0, w = 0, h = 0;    // Cells.
	int32_t  light  = 0;
	int32_t  build  = 0;    // Traced this paint (else kept from the cache); 2: where trace_mask says.
	uint32_t offset = 0;    // Into map_data.
	int32_t  pad    = 0;
};

struct Shaded_shadow_field {
	int32_t  x = 0, y = 0, z = 0, w = 0, h = 0, d = 0;    // Grid-local cells.
	int32_t  light  = 0;
	int32_t  build  = 0;
	uint32_t offset = 0;    // Into field_data.
	int32_t  pad[3] = {0, 0, 0};
};

struct Shaded_shadow_set {
	int32_t resolution = 2;
	int32_t area_w = 0, area_h = 0;      // Game area.
	int32_t grid_tx = 0, grid_ty = 0;    // World tile of grid cell (0, 0).
	int32_t screen   = 1;                // Maps hold Ts.
	int32_t ray_grid = 0;                // Maps also hold Tg, traced per cell.
	float   strength = 1.0f;
	// Per light: its own object's box, and index into maps or fields, -1
	// for none (T = 1).
	std::vector<Shaded_light_box>    light_boxes;
	std::vector<int32_t>             light_map;
	std::vector<int32_t>             light_field;
	std::vector<Shaded_shadow_map>   maps;
	std::vector<Shaded_shadow_field> fields;
	std::vector<uint8_t>             map_data;
	std::vector<uint8_t>             field_data;
	// CPU only: for a map with build 2, 1 where a cell is traced again
	// (indexed as map_data); its other cells are kept from an older map.
	std::vector<uint8_t> trace_mask;
	// CPU only: per light, the map cells its rectangle covers (w 0 for
	// none).  A light without a map this paint still takes its turn among
	// the strongest at a cell, so that a map traced in a partial paint is
	// the one a full paint traces.
	std::vector<Shaded_rect> light_cells;
};

struct Shaded_grid_volume;

/*
 *  CPU backend: each step is a plain function over the buffers.  Rectangles
 *  must already be clipped to the buffers' bounds.
 */
namespace Shaded_cpu {
	// Reset a rectangle to facing none, height 0, id 0.
	void clear_rect(Shaded_scene_buffers& buf, const Shaded_rect& r);
	// Fill a rectangle with one flat plane.
	void fill_plane(Shaded_scene_buffers& buf, const Shaded_rect& r, uint16_t height, uint8_t facing, uint16_t id);
	// Record the pixels an RLE shape paints at (xoff, yoff), clipped to clip.
	// Pixel values in [skip_from, 0xfe] are skipped (translucent).
	void record_spans(
			Shaded_scene_buffers& buf, const Shaded_rect& clip, const Shaded_object_context& obj, const unsigned char* rle,
			int xoff, int yoff, int skip_from);
	// The rounded geometry of an RLE frame (xleft, yabove, w x h) painted
	// for a kind != box volume of an xpx x ypx box whose axis is at (axu,
	// axv) pixels from the shape's origin: its silhouette (pixels in
	// [skip_from, 0xfe] left out) is given a bulge from a 3-4 chamfer
	// distance transform, which gives each pixel a depth towards the viewer
	// and so a height and a normal (rounded-report.md).
	void build_silhouette(
			const unsigned char* rle, int xleft, int yabove, int w, int h, int skip_from, Shaded_volume kind, int xpx, int ypx,
			float axu, float axv, Shaded_silhouette& out);
	// Record an RLE shape as record_spans does, with the heights and
	// normals of its silhouette (facing shaded_face_rounded).  Adds the
	// pixels written to written.
	void record_rounded(
			Shaded_scene_buffers& buf, const Shaded_rect& clip, const Shaded_object_context& obj, const Shaded_silhouette& sil,
			const unsigned char* rle, int xoff, int yoff, int skip_from, long& written);
	// Merge the thin south and east strips between stacked roof slabs
	// whose tops meet at one height into those tops (facing top, the slab's
	// top height), over r; reads outside r too.  Adds the pixels changed.
	void merge_roof_seams(Shaded_scene_buffers& buf, const Shaded_rect& r, long& merged);
	// The two halves of merge_roof_seams: the seams of rows y0..y1 of r, decided on the record as painted (read only, so
	// bands of rows may run at once), and their writing.
	void find_roof_seams(
			const Shaded_scene_buffers& buf, const Shaded_rect& r, int y0, int y1, std::vector<std::pair<int, uint16_t>>& seams);
	void write_roof_seams(Shaded_scene_buffers& buf, const std::vector<std::pair<int, uint16_t>>& seams);
	// Overwrite a rectangle of an 8-bit frame (indexed like the buffers) with
	// the debug view; lut maps a false colour code to a palette index.
	void resolve_view(
			const Shaded_scene_buffers& buf, const Shaded_light_params& params, const Shaded_rect& r, const uint8_t* lut,
			unsigned char* frame);
	// False colour code (index into the lut) for one pixel of a view.
	int view_code(const Shaded_scene_buffers& buf, const Shaded_light_params& params, int index);
	// Game pixels a light's reach may cover, unclipped and inclusive (x0 to
	// x1, y0 to y1); false if it reaches nothing.
	bool light_screen_span(
			const Shaded_light_params& params, const Shaded_light_record& light, float& x0, float& y0, float& x1, float& y1);
	// The same as a rectangle clipped to a w x h game area (maybe empty).
	Shaded_rect light_screen_rect(const Shaded_light_params& params, const Shaded_light_record& light, int w, int h);
	// Sort the lights into params.bins_x x params.bins_y screen bins, each
	// light into every bin its reach may cover.
	void build_bins(
			const Shaded_light_params& params, const std::vector<Shaded_light_record>& lights, std::vector<uint32_t>& offsets,
			std::vector<uint16_t>& list);
	// A light that sits inside a solid wall cell (a sconce on an east or south
	// facing wall, which Exult puts in the wall's own tile) is moved out of the
	// wall on its open side, so it lights the room and not the outside.
	// Returns whether it moved.
	bool mount_on_open_side(const Shaded_grid_volume& vol, Shaded_light_record& light);
	// Grid transmittance from p to a light whose own object is box: the
	// ray stops before that box, and is blocked if the cell it stops in is
	// solid (the end cells are otherwise skipped).
	// options: Shaded_grid_cpu ray options (shaded_ray_skip_low for a light
	// the screen-space trace already ran for).
	float grid_transmittance(
			const Shaded_grid_volume& vol, const Shaded_light_record& light, const Shaded_light_box& box, const Shaded_point& p,
			uint32_t options = 0);
	// Rows [y0, y1) of a grid field: the grid's transmittance from each
	// cell centre to the light into data + field.offset.
	void grid_field_rows(
			const Shaded_grid_volume& vol, const Shaded_light_params& params, const Shaded_light_record& light,
			const Shaded_light_box& box, const Shaded_shadow_field& field, int y0, int y1, uint8_t* data);
	// Cell rows [y0, y1) of the screen maps being built, over the cells
	// rectangle: per cell the lights are ranked by unshadowed light and the
	// top params.shadow_lights traced in screen space; the next
	// params.shadow_cheap take the cheap height walk (the rest keep 1).
	// Glows are left out.  With ray_grid, every light's map also gets the
	// grid's transmittance.  Adds the number of screen traces to traces and
	// of cheap walks to cheap.
	void screen_shadow_rows(
			const Shaded_scene_buffers& buf, const Shaded_light_params& params, const Shaded_light_record* lights,
			const uint32_t* bin_offsets, const uint16_t* bin_lights, const Shaded_grid_volume* ray_grid, Shaded_shadow_set& set,
			const Shaded_rect& cells, int y0, int y1, long& traces, long& cheap);
	// Cell rows [y0, y1) of the lightning flash's screen map (set.maps[0],
	// over the cells rectangle): the transmittance from each recorded
	// receiver along the flash's direction (flash.x, y, z, as a
	// directional light) up to the top of the grid, in screen space times,
	// with vol, the grid's.  Unrecorded receivers get 255.  Adds the number
	// of screen traces to traces.
	void flash_shadow_rows(
			const Shaded_scene_buffers& buf, const Shaded_light_params& params, const Shaded_grid_volume* vol,
			const Shaded_light_record& flash, Shaded_shadow_set& set, const Shaded_rect& cells, int y0, int y1, long& traces);
	// Rows [y0, y1) (of the map) of a depth-aware 3x3 blur of a screen map
	// into out + map.offset.
	void blur_shadow_rows(
			const Shaded_scene_buffers& buf, const Shaded_shadow_set& set, const Shaded_shadow_map& map, int y0, int y1,
			uint8_t* out);
	// Ts at a game pixel of the given height (height units): bilinear over
	// the 4 nearest cells, those of another height weighted down.
	float shadow_screen_at(
			const Shaded_scene_buffers& buf, const Shaded_shadow_set& set, const Shaded_shadow_map& map, int x, int y, int height);
	// Tg at a world point (unwrapped is fine) from a grid field.
	float shadow_grid_at(const Shaded_shadow_set& set, const Shaded_shadow_field& field, const Shaded_point& p);
	// Light level of every pixel of rows [y0, y1) of r into levels (indexed
	// like the buffers).  Bins as from build_bins.  With shadows, each
	// light but the self-light is scaled by 1 - strength * (1 - Ts * Tg)
	// and shadow_out (if not null) gets 255 * shadowed / unshadowed light.
	// With weather, the ambient (sky) term of a recorded pixel is dimmed
	// by the clouds over it as far as it is open to the sky, a lightning
	// flash lifts the faces it reaches, and wout's buffers (those not
	// null) get the weather outputs.  tint_out (if not null) gets the mean
	// colour of the lamp light at the pixel, weighted by what each light
	// adds, as 0x00rrggbb (shaded_default_tint where no lamp reaches).
	void light_rows(
			const Shaded_scene_buffers& buf, const Shaded_light_params& params, const Shaded_light_record* lights,
			const uint32_t* bin_offsets, const uint16_t* bin_lights, const Shaded_rect& r, int y0, int y1, uint8_t* levels,
			const Shaded_shadow_set* shadows = nullptr, uint8_t* shadow_out = nullptr, const Shaded_weather_set* weather = nullptr,
			const Shaded_weather_out* wout = nullptr, uint32_t* tint_out = nullptr, const uint16_t* covers = nullptr);
	// light_rows with the sun levels write compiled in (Write_sun) or out, so a pass without the sun colour runs the
	// loop as it was before the sun colour existed.  light_rows picks one.
	template <bool Write_sun>
	void light_rows_t(
			const Shaded_scene_buffers& buf, const Shaded_light_params& params, const Shaded_light_record* lights,
			const uint32_t* bin_offsets, const uint16_t* bin_lights, const Shaded_rect& r, int y0, int y1, uint8_t* levels,
			const Shaded_shadow_set* shadows, uint8_t* shadow_out, const Shaded_weather_set* weather,
			const Shaded_weather_out* wout, uint32_t* tint_out, const uint16_t* covers);
	// Relight rows [y0, y1) of r of an 8-bit frame (indexed like the
	// buffers): frame[i] = remap[levels[i] * 256 + frame[i]].
	void apply_light_rows(
			const Shaded_scene_buffers& buf, const Shaded_rect& r, int y0, int y1, const uint8_t* levels, const uint8_t* remap,
			unsigned char* frame);
	// apply_light_rows, then the flash row of flash_table (8 rows of 256)
	// and the fog row of fog_table (64 rows of 256) for each pixel's codes;
	// a null table (or code 0) leaves the pixel as remapped.
	void apply_weather_rows(
			const Shaded_scene_buffers& buf, const Shaded_rect& r, int y0, int y1, const uint8_t* levels, const uint8_t* remap,
			const uint8_t* fog_codes, const uint8_t* fog_table, const uint8_t* flash_levels, const uint8_t* flash_table,
			unsigned char* frame);
	// Relight rows [y0, y1) of r of an 8-bit frame at one light level,
	// dithered against world pixels as light_rows does for unlit pixels.
	void apply_level_rows(
			const Shaded_scene_buffers& buf, const Shaded_light_params& params, const Shaded_rect& r, int y0, int y1, float level,
			const uint8_t* remap, unsigned char* frame);
	// Mean luminance of indices 1..0xdf of a 6-bit palette, relative to day.
	float palette_luminance(const uint8_t* pal768, const uint8_t* day768);
	// Index in [first, last] of the colour of pal768 nearest (r, g, b).
	int nearest_colour(const uint8_t* pal768, int r, int g, int b, int first, int last);
	// CIELAB (D65) of a 6-bit sRGB colour.
	void colour_lab(int r, int g, int b, float lab[3]);
	// Index in [first, last] of the colour nearest lab, by CIELAB distance
	// with lightness weighted 4: pal_lab holds colour_lab of each index.
	int nearest_colour_lab(const float (*pal_lab)[3], const float lab[3], int first, int last);
	// A light stop's colours turned warm: each of colours 1..shaded_last_lit_index
	// keeps the stop's luminance and moves (by warmth, 0..1) from the stop's
	// own hue towards DAY's colour under an amber light.  SI's CANDLE,
	// SINGLE_LIGHT and MANY_LIGHTS palettes are pink for neutral stone, and
	// a ramp from the blue-teal night into pink passes through magenta.
	void warm_stop(const uint8_t* stop768, const uint8_t* day768, float warmth, uint8_t* out768);
	// Remap tables (shaded_remap_size bytes) from the ambient palette and the
	// reference palettes (DAY, CANDLE, SINGLE_LIGHT, MANY_LIGHTS), and the
	// palette to display with them.  Sets params.ambient_level; the stops
	// go into ramp if it is not null.
	void build_remap(
			const uint8_t* ambient768, const uint8_t* const refs[4], Shaded_light_params& params, uint8_t* remap,
			uint8_t* displayed768, Shaded_ramp* ramp, float warmth = 0.0f);
	// The full-colour ramp, for the light overlay: per (level, index) the
	// multiply (2 * scene * mul / 255, 128 = unchanged) and the additive
	// texel, as ARGB, that turn DAY's colour into the ramp's colour with no
	// palette snap.  The stops are black, the night (the 8-bit remap's
	// ambient row, mixed 45 % with the ambient palette's own colours, as in
	// mock-up G), the warmed CANDLE palette where the light pool is (pool =
	// its place between the ambient and full light) and DAY.
	// shaded_remap_size entries each.
	void build_colour_ramp(
			const uint8_t* ambient768, const uint8_t* const refs[4], const Shaded_light_params& params, float pool, float warmth,
			const uint8_t* remap, uint32_t* mul, uint32_t* add);
	// Overlay texels for rows y0..y1 of r: the ramp texel for each pixel's
	// level and unlit index; where the lamp light is not the table's
	// default colour (tint, may be null), the lamps' share above the
	// ambient row amb_q takes that colour; then the fog in front of it
	// (fog_codes may be null).  fog_rgb is the fog colour 0..255; out_* are
	// gw wide.  The unlit pixels are copied to world for the shown check.
	// sun (may be null) is each pixel's share of the sun's light, 0..255, and
	// sun_gain six channel gains (sun r, g, b, then shade r, g, b; 256 = 1):
	// the pixel's colour is multiplied by their mix, before the fog.
	// lut (may be null): a colour look (lut_core.h) the pixel's shown colour goes through, after the fog, at
	// lut_strength per cent; only the relit indices are graded.  Returns the number of pixels graded (0 without lut).
	long colour_rows(
			const Shaded_scene_buffers& buf, const Shaded_rect& r, int y0, int y1, const uint8_t* levels,
			const unsigned char* frame, const uint32_t* mul_tab, const uint32_t* add_tab, const uint32_t* tint, int amb_q,
			const uint8_t* day768, const uint8_t* fog_codes, const uint8_t* fog_amt, const uint8_t* fog_lit, const int* fog_rgb,
			int gw, uint32_t* out_mul, uint32_t* out_add, uint8_t* world, const uint8_t* sun = nullptr,
			const int* sun_gain = nullptr, const Lut_core::Table* lut = nullptr, int lut_strength = 100);
}    // namespace Shaded_cpu

// Which parts of the shadows are traced (EXULT_SHADED_SHADOW_PARTS).
constexpr int shaded_shadow_parts_both   = 0;    // Screen space and grid.
constexpr int shaded_shadow_parts_screen = 1;
constexpr int shaded_shadow_parts_grid   = 2;

class Shaded_workers;

/*
 *  The scene recorder.  One instance (get()); recording() is non-null only
 *  while the world is being painted with recording on.
 */
class Shaded_light final : public Shape_paint_listener {
public:
	static Shaded_light& get();

	static Shaded_light* recording() {
		return active;
	}

	bool is_enabled() const {
		return record_on;
	}

	// The shaded light option (config, EXULT_SHADED_LIGHT, or a dump run) is
	// on.  The clock then picks palettes with lamps ignored.
	bool lighting_enabled() const {
		return lighting_on;
	}

	// Lighting relights the world this paint (night palettes).
	bool lighting_active() const {
		return lit_active;
	}

	// The object's art is not drawn this paint: lighting relights the world
	// and its row sets shaded_row_hidden.
	bool hides(const Game_object& obj) const;

	// Lighting is on and so are traced shadows; the occlusion grid then
	// turns itself on.
	bool shadows_wanted() const {
		return lighting_on && params.shadows != 0;
	}

	// The sun's colour (sun_tint.h) for the overlay: on when the option and its
	// ramp are there; gains are sun r, g, b then shade r, g, b, 256 = unchanged.
	void set_sun_colour(bool on, const int gains[6]);

	bool sun_gains_active() const {
		for (const int g : sun_gains) {
			if (g != 256) {
				return true;
			}
		}
		return false;
	}

	// The sun's colour is drawn by the overlay (the full-colour option and the
	// sun are on with lighting), so the clock leaves the palette untinted.
	bool sun_colour_wanted() const {
		return lighting_on && params.sun != 0 && sun_colour_on && (colour_env == 0 ? false : (colour_env > 0 || colour_option));
	}

	// A colour look is chosen and the overlay can show it: lighting is on, full colour is wanted and a look is active.
	// By day too, so DAY and OVERCAST stay lit (at the identity ramp) to carry the grade.
	bool lut_wanted() const;

	// The moons (Black Gate, config/video/moons/enabled): one is up and lighting this paint; the phase index of the moon
	// called name (-1 if there is none); the sets of ceilings built for the brighter moon, which is 0 with the option off.
	bool moons_lit() const {
		return moon_active;
	}

	int moon_phase_of(const std::string& name) const;

	long long moon_ceiling_builds() const {
		return moon_builds;
	}

	// Lighting is on and so is the sun (the grid then runs too).
	bool sun_wanted() const {
		return lighting_on && params.sun != 0;
	}

	// Lighting is on and so is weather lighting (the grid then runs too).
	bool weather_wanted() const {
		return lighting_on && params.weather != 0;
	}

	// Clouds show as patches of reduced sky light, not as sprites.
	bool cloud_shadows_shown() const {
		return weather_wanted() && params.cloud_shadows > 0.0f && lit_active;
	}

	// Lightning_effect's flash: on = the flash starts, false = it ends.
	// Starting returns true when shaded light shows it (a brief strong sky
	// light from a direction, with traced shadows), false when the caller
	// must show the LIGHTNING palette as before.  A flash is shown on at
	// least one painted frame, however soon it ends.
	bool lightning(bool on);
	// Around Rain_effect's drops (lamp_lit: rain or snow, not sparkles):
	// while weather lighting relights precipitation in this paint, the
	// pixels they paint are marked, so the light pass gives them the light
	// at their screen position instead of their surface's.
	void begin_particles(bool lamp_lit);
	void end_particles();

	// Palettes lighting works over: DUSK/DAWN, NIGHT and SPELL, and with
	// weather lighting OVERCAST, and DAY while there is weather.
	static bool lightable_palette(int n);
	// Called by Palette for the colours it is about to display: palnum is
	// its palettes.flx number (-1 = none), world is set when the palette was
	// loaded by number, transition when it is a clock transition into or out
	// of a lightable palette.  Returns true and puts the colours to display
	// in out768 when lighting takes over; false shows in768 unchanged.
	bool filter_palette(const unsigned char* in768, int palnum, bool world, bool transition, unsigned char* out768);

	// At the top of Game_window::paint, with a main actor: runs the debug
	// hooks and gathers the lights.  True if the paint must cover the
	// whole game area.
	bool prepare_paint();
	// Right after prepare_paint: while shadows are on, a moving occluder
	// shades beyond its own rectangle, so grow the paint rectangle (game
	// pixels) by the screen rectangles of the lights it touches.
	void widen_paint(int& x, int& y, int& w, int& h);
	// Around Game_render::paint_map in Game_window::paint.
	void begin_paint(Image_window8& win, bool full);
	void end_paint(Image_window8& win, bool full);
	// After the sprite effects: the light pass, debug views and dumps.
	void finish_paint(Image_window8& win, bool full);
	// At the end of Game_window::paint: the rows the paint lit go to the
	// full-colour overlay at the next show.
	void finish_overlay(Image_window8& win);
	// Image_window::show calls this first while the overlay is on: what was
	// drawn over the world (text, a map) stays unlit; then the overlay is
	// sent.  after_show reads back test screens (EXULT_SHADED_SCREEN_EVERY).
	void before_show();
	void after_show();
	// A paint with no lit world (no main actor): no overlay over it.
	void drop_overlay(Image_window8& win);
	// After a world paint outside Game_window::paint (crystal balls, save
	// thumbnails): while lighting is active, relight that rectangle (game
	// pixels) at the ambient level, as the palette shown expects.
	void relight_ambient(Image_window8& win, int x, int y, int w, int h);
	// Around obj->paint() for a world object (ox, oy = its shape location).
	void begin_object(const Game_object& obj, int ox, int oy);
	void end_object();
	// Record a flat plane (chunk flats, dungeon blackness) at a lift.
	void record_plane(int x, int y, int w, int h, int lift, uint8_t face);
	// Next debug view; returns it.
	Shaded_view        cycle_view();
	static const char* view_name(Shaded_view view);
	// World position (tiles, lifts) of a recorded game pixel.
	void world_position(int x, int y, float& wx, float& wy, float& wz) const;
	// Read the sliders and the shadow settings again from exult.cfg (after
	// the Options window wrote them). The on/off option and the thread
	// count keep their startup values.
	void reload_sliders();

	const Shaded_light_params& get_params() const {
		return params;
	}

	const Shaded_scene_buffers& get_buffers() const {
		return buffers;
	}

	const std::vector<Shaded_light_record>& get_lights() const {
		return lights;
	}

	void shape_painted(int xoff, int yoff, Shape_frame& shape, bool translucent, int xfcnt) override;
	~Shaded_light() override;

private:
	using Clock = std::chrono::steady_clock;

	static Shaded_light*                             active;    // Set while recording a paint.
	Shaded_light_params                              params;
	Shaded_scene_buffers                             buffers;
	Image_buffer8*                                   target = nullptr;    // Buffer painted into.
	Shaded_rect                                      clip;                // Paint clip, within bounds.
	Shaded_object_context                            object;
	bool                                             in_object    = false;
	bool                                             in_particles = false;      // Marking rain or snow.
	Image_buffer8*                                   recorded     = nullptr;    // Recorded paint, until finish_paint.
	bool                                             record_on    = false;      // Config or dump.
	std::unordered_map<const Game_object*, uint16_t> object_index;
	std::vector<const Game_object*>                  object_owners;    // By id - 1.
	uint16_t                                         main_actor_id = shaded_id_none;
	bool                                             finish_due    = false;    // Recorded, finish_paint not run.
	// Config (config/video/shaded_light/...); sliders in params.
	bool lighting_on = false;
	// Shadow switches for headless runs (EXULT_SHADED_SHADOW_CACHE, _PARTS,
	// _GRID): caches on, which parts (shadow_parts_*), grid by rays.
	bool shadow_cache    = true;
	int  shadow_parts    = 0;
	bool shadow_grid_ray = false;
	// Light pass workers (params.threads - 1 of them, made when needed).
	std::unique_ptr<Shaded_workers> workers;
	std::string                     thread_check;    // For the dump info.
	// The light table (shaded_light.txt), keyed by (shape, frame or -1).
	std::map<std::pair<int, int>, Shaded_light_entry> light_table;
	std::string                                       table_game;    // Game and mod it was read for.
	bool                                              table_loaded = false;
	int                                               table_radius = 0;    // Largest radius, tiles.
	// The glows section: objects that glow without being light sources in
	// the game (shape_info.txt's light_data), keyed as light_table is; and
	// the shapes it names, for a cheap look at each object.
	std::map<std::pair<int, int>, Shaded_light_entry> glow_table;
	std::vector<uint8_t>                              glow_shapes;
	// Shapes with a lights or glows row that sets shaded_row_hidden.
	std::vector<uint8_t> hidden_shapes;
	// The magic section: Light, Great Light.
	std::array<Shaded_light_entry, shaded_magic_kinds> magic_table{Shaded_default_magic(0), Shaded_default_magic(1)};
	// The volumes section, keyed by (shape, frame or -1): Shaded_volume.
	std::map<std::pair<int, int>, uint8_t> volume_table;

	// Rounded silhouettes by frame, skip value, kind, box and offset of the
	// shape from the box origin; cleared with the game or when large.
	struct Silhouette_key {
		const void* frame;
		int         skip_from, kind, xtiles, ytiles, du, dv;

		bool operator==(const Silhouette_key& o) const {
			return frame == o.frame && skip_from == o.skip_from && kind == o.kind && xtiles == o.xtiles && ytiles == o.ytiles
				   && du == o.du && dv == o.dv;
		}
	};

	struct Silhouette_hash {
		size_t operator()(const Silhouette_key& k) const {
			size_t h = std::hash<const void*>()(k.frame);
			for (const int v : {k.skip_from, k.kind, k.xtiles, k.ytiles, k.du, k.dv}) {
				h = h * 1000003u ^ std::hash<int>()(v);
			}
			return h;
		}
	};

	std::unordered_map<Silhouette_key, Shaded_silhouette, Silhouette_hash> silhouettes;
	Shaded_rounded_extent                                                  object_extent;    // Of the object being painted.
	std::vector<Shaded_rounded_extent> object_extents;        // Per object record, for the dump check.
	long                               rounded_pixels = 0;    // Written this paint.
	long                               seam_pixels    = 0;    // Merged this paint.
	// Lights of the current paint: the object lit by each (the bearer for
	// carried lights), the light object itself and where its row came from.
	std::vector<Shaded_light_record> lights;
	std::vector<const Game_object*>  light_objects;
	// Lights mounted in a wall's tile move out on the room side (EXULT_SHADED_WALL_MOUNT=0: off, for comparisons).
	bool                            wall_mount = true;
	std::vector<const Game_object*> light_sources;
	std::vector<Shaded_light_row>   light_rows;
	uint64_t                        light_hash    = 0;
	bool                            warned_lights = false;
	// shaded_light_covers record ids per light: the objects drawn over its
	// bearer, which it does not light; and their hash, for the levels key.
	std::vector<uint16_t> light_covers;
	uint64_t              covers_hash = 0;
	// Palette state (filter_palette): the ambient palette A, the remap
	// tables built from it, and the palette displayed while active.
	bool                       lit_active         = false;
	bool                       need_full          = false;    // Next paint must be full.
	bool                       seen_world_palette = false;
	bool                       applied_palette    = false;    // prepare_paint's one apply.
	bool                       have_ambient       = false;
	int                        clock_palette      = -1;    // Last palnum filtered.
	float                      ambient_y          = 0;     // Y of A, relative to DAY.
	float                      remap_slider       = -1;    // params.ambient of the remap.
	float                      remap_tint         = -1;    // params.night_tint of the remap.
	std::string                remap_game;
	std::vector<unsigned char> ambient_pal;      // 768: A.
	std::vector<unsigned char> displayed_pal;    // 768: B'.
	std::vector<uint8_t>       remap;            // shaded_remap_size.
	// The full-colour light overlay (see Shaded_cpu::build_colour_ramp).
	unsigned              lut_seen_key      = 0;        // Lut_look's key at the last paint.
	bool                  sun_colour_on     = false;    // The sun tint option is on and has a ramp.
	int                   sun_gains[6]      = {256, 256, 256, 256, 256, 256};
	bool                  colour_option     = true;     // config colour.
	int                   colour_env        = -1;       // EXULT_SHADED_COLOUR: 0 off, 1 on, 2 forced without a renderer.
	float                 colour_warmth     = 0.5f;     // How warm the lamp colour is (1 = amber, 0 = the game's palette).
	float                 colour_pool       = 0.55f;    // Where the candle colours sit between ambient and full light.
	float                 colour_tab_warmth = -1;
	float                 colour_tab_pool   = -1;            // colour_pool of the tables.
	bool                  colour_mode       = false;         // Lighting is shown by the overlay, not by the remap.
	bool                  overlay_sent      = false;         // The window has the whole overlay.
	int                   ov_send_y0 = 0, ov_send_y1 = 0;    // Rows to send at the next show.
	bool                  colour_resend  = false;            // The overlay moved (a scroll): send all of it.
	bool                  colour_painted = false;            // This paint made overlay texels.
	std::vector<uint32_t> colour_mul_tab;                    // shaded_remap_size.
	std::vector<uint32_t> colour_add_tab;
	std::vector<uint32_t> ov_mul;    // Game area, as sent to the window.
	std::vector<uint32_t> ov_add;
	std::vector<uint8_t>  ov_world;    // The unlit world the overlay was made for.
	int                   ov_w = 0, ov_h = 0;
	void                  shift_overlay(int dx, int dy);
	// The Relit tier (imagewin/gpuworld): the GPU lights the recorded world when config/video/relit/enabled
	// is on and its pipelines are built; every other case is the CPU path above, unchanged.  The lit world
	// is a texture drawn in the overlay's place (Image_window::set_relit_overlay); ov_world is the unlit
	// frame it was made for, so what is drawn over the world since is shown as drawn (the patch).
	bool                  relit_option  = false;               // config/video/relit/enabled.
	bool                  relit_route   = false;               // The GPU draws the world this paint.
	int                   relit_logged  = -1;                  // The state last logged (RELIT: lines).
	bool                  relit_full    = true;                // Send every row of the planes at the next show.
	bool                  relit_rebuild = true;                // Make the planes again from the recorder (a scroll, a new size).
	int                   relit_y0 = 1 << 30, relit_y1 = 0;    // Rows of the planes changed since the last show.
	std::vector<uint8_t>  relit_surface, relit_normals;        // RGBA planes of the recorder (Gpu_world_core::Make_row).
	std::vector<uint32_t> relit_patch;                         // Pixels changed since the record, ARGB (alpha 0 = none).
	std::vector<uint8_t>  relit_patch_rows;                    // Per row: the patch has a pixel.
	std::vector<uint8_t>  relit_palette;                       // 768, the last one sent.
	// The tier's inputs beyond the recorder: material classes (environment.txt read for the tier alone when the
	// environment option is off), the look file's colours, and the per-object table of one conversion.
	Environment_core::Data                  relit_env;
	bool                                    relit_env_loaded = false;
	Gpu_world_core::Look                    relit_look;
	std::string                             relit_look_game;    // The game the look was read for (empty: not yet).
	std::vector<Gpu_world_core::Pixel_info> relit_objects;
	// hd_lights.txt (materials, glow): the bundled file of the game, or <PATCH>/hd_lights.txt in its place.
	Gpu_world_core::Shape_look relit_shapes;
	std::string                relit_shapes_game;           // The game it was read for (empty: not yet).
	bool                       relit_any_glow = false;      // An object of the last conversion glows (the halo passes run).
	bool                                  relit_flash_live = false;      // A lightning flash is fading on the Relit path...
	std::chrono::steady_clock::time_point relit_flash_start;             // ...since this strike.
	int                                   relit_log_frames = -1;    // EXULT_RELIT_LOG_LIGHTS: frames left to log (-1: not read).
	// The roof map from the environment's shelter (only with config/video/roof_map/weather): rebuilt when the view nears
	// its edge or the shelter grid is.
	std::vector<uint8_t> relit_roof;
	std::vector<uint8_t> relit_shelter;
	uint64_t             relit_roof_serial = 0;
	int                  relit_roof_tx = 0, relit_roof_ty = 0;
	long long            relit_roof_builds = -1;

public:
	// True while the GPU lights the world.
	bool relit_active() const {
		return relit_route;
	}

private:
	void                                  relit_log(int state, const std::string& text);
	void                                  relit_set_route(bool route, Image_window8* win, const std::string& why);
	void                                  relit_convert_rows(int y0, int y1, int x0, int x1);
	void                                  relit_load_look();
	void                                  relit_load_shapes();
	bool                                  relit_build_roof_map(int tiles_x, int tiles_y);
	const Environment_core::Data*         relit_materials();
	void                                  relit_fill_moons(Gpu_world_core::Frame_params& fp);
	void                                  relit_record(int y0, int y1, int x0, int x1);
	bool                                  relit_show(Image_window8& win);
	void                                  relit_log_frame(const Gpu_world_input& in);
	void                                  palette_rgb(std::vector<uint8_t>& out);
	bool                                  screen_dumps  = false;    // EXULT_SHADED_DUMP_SCREEN.
	int                                   screen_every  = 0;        // EXULT_SHADED_SCREEN_EVERY (ms).
	int                                   screens_taken = 0;
	std::chrono::steady_clock::time_point last_screen{};
	int                                   screen_dump = -1;    // Dump whose screen is read back next paint.
	void                                  dump_screen(int number);
	// Colour mode follows the options and the window; true if it changed.
	bool update_colour_mode();

	// Fills the overlay for a band; null outside the colour pass.
	struct Colour_target {
		const unsigned char*   frame;
		int                    fog_rgb[3];
		bool                   fog;
		const int*             sun_gain     = nullptr;    // The sun's colour gains, or null for none.
		const Lut_core::Table* lut          = nullptr;    // The colour look, or null for none.
		int                    lut_strength = 100;
	};

	const Colour_target*              colour_target = nullptr;
	uint32_t*                         tint_target   = nullptr;    // light_pass's tint_out.
	int                               colour_amb_q  = 0;          // Ambient row of the colour ramp.
	Shaded_ramp                       ramp;
	std::vector<std::vector<uint8_t>> ref_pals;         // shaded_ref_palettes, 768 each.
	std::string                       refs_game;        // Game the refs were read for.
	uint64_t                          lit_hash = 0;     // Light hash of the last lit paint.
	std::array<float, 48>             lit_sliders{};    // Sliders of the last lit paint.
	int                               lit_grid = -1;    // Grid generation of the last lit paint.
	std::vector<unsigned char>        unlit_frame;      // Frame before the pass, for dumps.
	long                              relit_pixels   = 0;
	long long                         widened_need   = 0;    // prepare_paint's full paints, by cause.
	long long                         widened_lights = 0;
	long long                         widened_scroll = 0;
	long long                         widened_shadow = 0;    // widen_paint and grid changes.

	// Traced shadows of the current paint, and their caches: grid fields
	// and screen maps by everything they depend on.
	struct Shadow_stats {
		int    lights        = 0;    // With a map or field.
		int    maps          = 0;
		int    maps_reused   = 0;
		long   cells         = 0;    // Of all maps.
		long   traces        = 0;    // Screen traces run.
		long   cheap         = 0;    // Cheap height walks run.
		int    maps_partial  = 0;    // Built from an older version.
		long   cells_kept    = 0;    // Of those, cells not traced again.
		int    fields_built  = 0;
		int    fields_reused = 0;
		double field_us      = 0;
		double screen_us     = 0;
		double sync_us       = 0;    // Timing only (EXULT_SHADED_TIMING):
		double hash_us       = 0;    // grid sync, record rectangle hashes,
		double key_us        = 0;    // cache key building, and cache copies.
		double copy_us       = 0;
	};

	// Sums of the pass timers, over all shadow passes and over those of
	// full paints.
	struct Shadow_timers {
		double    sync = 0, hash = 0, key = 0, copy = 0, field = 0, screen = 0, total = 0;
		long long maps_built = 0, maps = 0, traces = 0, cheap = 0, partial = 0, kept = 0;

		void add(const Shadow_stats& st, double us) {
			sync += st.sync_us;
			hash += st.hash_us;
			key += st.key_us;
			copy += st.copy_us;
			field += st.field_us;
			screen += st.screen_us;
			total += us;
			maps_built += st.maps - st.maps_reused;
			maps += st.maps;
			traces += st.traces;
			cheap += st.cheap;
			partial += st.maps_partial;
			kept += st.cells_kept;
		}
	};

	// The parts of the last map cache key of each light, to count which
	// part of the key changes (timing only).
	struct Key_parts {
		int64_t                light_hash = 0;
		int64_t                record     = 0;
		std::array<int64_t, 4> scroll{};
	};

	struct Shadow_cache_entry {
		Shaded_shadow_map    map;
		Shaded_shadow_field  field;
		std::vector<uint8_t> data;
		long long            used = 0;    // shadow_paints when last used.
		// Maps: the values before the blur, and the record blocks under
		// the light's rectangle they were traced from, so that a newer
		// version traces again only what the record changes can shade.
		std::vector<uint8_t>  raw;
		std::vector<uint64_t> blocks;
		Shaded_rect           rect;    // The light's rectangle.
		int                   area_w = 0, area_h = 0;
	};

	using Shadow_key = std::vector<int64_t>;
	// A map key starts with the light's own part (shape, frame, position,
	// radius, intensity, flags).
	constexpr static size_t                  shadow_base_size     = 8;
	constexpr static size_t                  shadow_versions_kept = 4;
	Shaded_shadow_set                        shadow_set;
	bool                                     shadow_set_on = false;    // This paint's pass used it.
	Shadow_stats                             shadow_stats;
	std::map<Shadow_key, Shadow_cache_entry> field_cache;
	std::map<Shadow_key, Shadow_cache_entry> map_cache;
	std::vector<uint8_t>                     shadow_scratch;
	// Hashes of the record (heights, ids, normals) in blocks of
	// shaded_record_block pixels over the game area, for the screen map
	// keys; the blocks under the paints since the last update are hashed
	// again.
	std::vector<uint64_t>             record_blocks;
	int                               record_blocks_w = 0;    // Game area they cover.
	int                               record_blocks_h = 0;
	Shaded_rect                       record_dirty;
	bool                              record_dirty_all = true;
	std::vector<uint64_t>             object_keys;         // By id - 1: what the traces read of it.
	std::vector<uint8_t>              object_key_stale;    // By id - 1: painted since.
	std::vector<Shaded_rect>          retrace_box;         // By light: cells traced of a build 2 map.
	std::vector<std::vector<uint8_t>> map_raws;            // Of the maps built, before the blur.

	// Light levels kept from the last lit paint: what they were lit from
	// (the record blocks, a key of the parameters, each light's map), and
	// the blocks of this paint to light afresh.
	struct Lit_map {
		Shaded_shadow_map    map;
		std::vector<uint8_t> data;
	};

	bool                          levels_valid = false;
	uint64_t                      lit_key      = 0;
	uint64_t                      paint_key    = 0;
	std::vector<uint64_t>         lit_blocks;
	std::map<Shadow_key, Lit_map> lit_maps;
	std::vector<uint8_t>          fresh_blocks;
	long long                     shadow_paints    = 0;
	int                           field_generation = -1;    // Grid generation of field_cache.
	std::string                   shadow_info;              // For the dump info.
	// Weather: what the effects reported, the pass's inputs, and caches.
	// (Held by pointer: shadedweather.h includes this header.)
	std::unique_ptr<Shaded_weather_input>           weather_input;
	std::unique_ptr<Shaded_weather_set>             weather_set;                       // Sky map, clouds and masks.
	bool                                            weather_set_on         = false;    // This paint's pass used it.
	bool                                            weather_present        = false;    // Clouds or fog now (last gather).
	bool                                            last_weather_present   = false;
	float                                           overcast_target        = 0.0f;    // 1 while the world palette is OVERCAST.
	float                                           shadow_strength_config = 1.0f;    // Before the overcast softening.
	float                                           shadow_softness_config = 1.0f;
	float                                           sun_soft_config = 0.5f;    // Penumbra before the overcast widening, tiles.
	uint64_t                                        cloud_hash      = 0;
	uint64_t                                        lit_cloud_hash  = 0;
	int                                             open_generation = -1;    // What the sky map was built for.
	int                                             open_origin_tx = 0, open_origin_ty = 0, open_size_x = 0, open_size_y = 0;
	float                                           open_fade = -1.0f;
	std::unordered_map<const Shape_frame*, int32_t> cloud_mask_cache;        // Frame to index in weather_set.masks.
	int                                             cloud_mask_blur = -1;    // Blur of the cached masks.
	std::string                                     cloud_mask_game;
	// The clouds as lit: the effect moves them every 100 ms, and each step
	// would relight the whole game area, so the shadows follow in steps of
	// cloud_step_ms (EXULT_SHADED_CLOUD_STEP; 0 = every paint).
	Clock::time_point cloud_latch_at;
	int               cloud_step_ms = 500;
	// The coarse cloud cover map (config weather/cloud_map, EXULT_SHADED_CLOUD_CELL):
	// cloud_cell 0 = off (the per-pixel cover), else the grid spacing in world
	// pixels.  Held by pointer: shadedweather.h includes this header.
	int                               cloud_cell = 0;
	std::unique_ptr<Shaded_cloud_map> cloud_map;
	bool                              cloud_map_valid = false;
	uint64_t                          cloud_map_hash  = 0;    // What it was built for.
	int                               cloud_map_blur = -1, cloud_map_cell = 0;
	long long                         cloud_map_builds = 0;
	double                            cloud_map_us     = 0;
	void                              prepare_cloud_map();
	// EXULT_SHADED_VERIFY also lights each checked paint without the map and compares (debug).
	bool cloud_map_suspend = false;
	// The speed-pass shortcuts of the light pass (cloud cells, ...): on unless EXULT_SHADED_FAST=0; the shortcuts give the
	// levels the plain loops give, and the verify check compares the two.
	bool      fast_paths        = true;
	int       lightbench_reps   = 0;    // EXULT_SHADED_LIGHTBENCH: repeat the light pass this many times once (a measuring tool).
	int       lightbench_paints = 0;
	void      bench_light_pass();
	long long cloud_cmp_paints = 0, cloud_cmp_px = 0, cloud_cmp_max_level = 0, cloud_cmp_cover_n = 0;
	double    cloud_cmp_cover_max = 0, cloud_cmp_cover_sum = 0;
	// The weather palettes (FOG, LIGHTNING; raw 6-bit, 768 each) and the
	// fog tables fitted to FOG, built once per game.
	std::vector<std::vector<uint8_t>> weather_pals;
	std::string                       weather_refs_game;
	std::vector<uint8_t>              fog_table;    // shaded_fog_table_size.
	float                             fog_fit_mix   = 0.0f;
	float                             fog_colour[3] = {0.0f, 0.0f, 0.0f};
	// The Avatar's tile and the scroll tile of the last lit paint with fog.
	std::array<int, 6> fog_track{};    // Avatar tile, scroll, drift step.
	std::array<int, 6> lit_fog_track{-1, -1, -1, -1, -1, -1};
	float              fog_drift_speed   = 0.2f;     // Tiles per second (config weather/fog_drift, percent of 0.2).
	bool               weather_test      = false;    // EXULT_SHADED_WEATHER_TEST.
	bool               weather_test_done = false;
	// Lightning: the flash shown now, its direction (tiles, tiles, lifts
	// per unit, towards the flash), the flash tables fitted to LIGHTNING
	// and the flash dumps left to take (EXULT_SHADED_DUMP_FLASH).
	bool                 flash_on          = false;
	bool                 flash_shown       = false;    // Painted at least once.
	bool                 flash_end_pending = false;    // Ended before it was painted.
	int                  flash_count       = 0;
	float                flash_dir[3]      = {0.0f, 0.0f, 1.0f};
	std::vector<uint8_t> flash_table;    // shaded_flash_table_size; built, not applied.
	int                  flash_dumps_left  = 0;
	int                  flash_dumps_taken = 0;
	long                 flash_traces      = 0;    // Of the last flash pass.
	double               flash_pass_us     = 0;
	double               flash_us          = 0;    // Totals over all flash passes.
	std::string          weather_info;             // For the dump info.
	// Sun: the clock's minute the direction was worked out for (-1 =
	// none), the configured shadow settings it scales, and what the
	// ceilings and the daylight map were built for.
	int                sun_minute   = -1;
	bool               sun_lit      = false;    // The sun's daylight lights DAY (last gather).
	bool               last_sun_lit = false;
	float              sun_up       = 0.0f;    // Sine of the sun's hour angle, 0 at night.
	float              sun_hour     = 0.0f;    // Hours of the clock, fractional.
	std::array<int, 9> sun_built{};            // Grid generation, origin, size, direction, slope, canopy.
	bool               sun_built_valid = false;
	long long          sun_builds      = 0;    // Ceilings built, all paints.
	double             sun_prep_us     = 0;
	// Moons (Black Gate; config/video/moons/...): the data, loaded once while the option is on, and the lighting they
	// give.  Nothing is computed or allocated while moon_data is empty.  The states are worked out once per game minute;
	// the weather (cloud, rain, fog) scales the light after that.  moon_pass is made only while a moon is up.
	Moons::Data                       moon_data;
	std::string                       moon_game;    // Game the data was loaded for.
	bool                              moons_loaded = false;
	bool                              moon_enabled = false;    // config/video/moons/enabled (and Black Gate).
	bool                              moon_shadows = true;     // config/video/moons/shadows.
	std::string                       moon_test_weather;       // EXULT_MOONS_WEATHER=rain|overcast|fog (test only).
	int                               moon_key    = -1;        // Game minute the states were worked out for.
	bool                              moon_active = false;     // A moon lights this paint.
	bool                              moon_only   = false;     // The weather pass runs for the moons alone.
	int                               moon_bright = -1;        // Index of the brighter moon (kept with 10% hysteresis).
	std::vector<Moons::Moon_state>    moon_states;
	std::vector<float>                moon_light;                // Per moon: strength x illumination x altitude x night.
	float                             moon_raw_bright = 0.0f;    // Before the weather.
	float                             moon_raw_fill   = 0.0f;
	float                             moon_k_bright   = 0.0f;     // After the weather.
	float                             moon_dir[2]{0.0f, 0.0f};    // The brighter moon's direction on the ground (unit).
	float                             moon_k_fill = 0.0f;
	int                               moon_dim    = -1;    // Index of the dimmer moon with the most light, or -1.
	std::array<int, 9>                moon_built{};        // Grid generation, origin, size, direction, slope.
	bool                              moon_built_valid = false;
	long long                         moon_builds      = 0;    // Ceilings built, all paints (moon_traces in the dump).
	double                            moon_prep_us     = 0;
	std::unique_ptr<Shaded_moon_pass> moon_pass;
	// Headless debug hooks (EXULT_SHADED_HOUR, EXULT_SHADED_TELEPORT).
	int  pending_hour     = -1;
	int  pending_day      = -1;
	int  pending_minute   = 0;
	bool pending_teleport = false;
	int  pending_spawn    = 0;    // EXULT_SHADED_SPAWN (test only).
	int  teleport_to[3]   = {0, 0, 0};
	// Headless dumps (EXULT_SHADED_DUMP).
	std::string       dump_dir;
	std::vector<int>  dump_at;    // ms after the first recorded full paint.
	size_t            dump_next     = 0;
	bool              clock_started = false;
	Clock::time_point first_paint;
	// Timing (EXULT_SHADED_TIMING).
	bool                            timing = false;
	Clock::time_point               paint_start;
	long long                       full_paints        = 0;
	double                          paint_map_us       = 0;    // Totals over full paints.
	double                          record_us          = 0;
	double                          paint_record_us    = 0;    // In the current paint.
	long long                       paints             = 0;    // All paints, full or not.
	double                          paint_pixels       = 0;    // Total clip area.
	double                          all_paint_us       = 0;
	double                          all_record_us      = 0;
	long long                       light_passes       = 0;    // Light pass, all and full paints.
	long long                       full_light_passes  = 0;
	double                          all_light_us       = 0;
	double                          full_light_us      = 0;
	long long                       shadow_passes      = 0;    // Shadow pass, all and full paints.
	long long                       full_shadow_passes = 0;
	double                          all_shadow_us      = 0;
	double                          full_shadow_us     = 0;
	double                          shadow_field_us    = 0;    // Totals over all passes.
	double                          shadow_screen_us   = 0;
	double                          weather_prep_us    = 0;    // Sky maps and cloud masks, all paints.
	long long                       shadow_cache_hits  = 0;
	Shadow_timers                   all_shadow_timers;
	Shadow_timers                   full_shadow_timers;
	double                          prepare_sync_us     = 0;    // grid sync in prepare_paint, all paints.
	long long                       widen_calls         = 0;    // widen_paint calls that could grow a paint,
	long long                       widen_grew          = 0;    // those that did,
	double                          widen_px_before     = 0;    // and the pixels before and after.
	double                          widen_px_after      = 0;
	long long                       maps_built_total    = 0;    // Screen maps built and reused, all passes.
	long long                       maps_reused_total   = 0;
	long long                       fields_built_total  = 0;
	long long                       fields_reused_total = 0;
	std::map<Shadow_key, Key_parts> last_key_parts;
	long long                       key_new         = 0;    // Map key checks: no earlier key for the light,
	long long                       key_same        = 0;    // the same key,
	long long                       key_light       = 0;    // the global light hash differed,
	long long                       key_record      = 0;    // the record rectangle hash differed,
	long long                       key_scroll      = 0;    // the scroll differed,
	long long                       key_only_light  = 0;    // only the light hash differed,
	long long                       key_only_scroll = 0;    // only the scroll differed,
	long long                       key_only_ls     = 0;    // only light hash and scroll differed.
	// Verify (EXULT_SHADED_VERIFY): after each lit paint, light the whole
	// game area afresh and count the pixels where the levels differ.
	bool              verify_on            = false;
	long long         verify_paints        = 0;
	long long         verify_bad_paints    = 0;
	long long         verify_bad_px        = 0;
	long long         verify_colour_bad_px = 0;    // Overlay texels that differ from a fresh pass's.
	long long         verify_fast_paints   = 0;    // Paints whose shortcut levels were compared with the plain loops'.
	long long         verify_fast_bad_px   = 0;    // Pixels (any weather output) where they differ.
	long long         verify_seam_paints   = 0;    // Paints whose roof seams were found in bands and compared with one pass.
	long long         verify_seam_bad      = 0;    // Of them, those where the lists differ.
	long long         overlay_shows        = 0;    // before_show calls, and their time.
	double            overlay_show_us      = 0;
	long long         verify_skipped       = 0;
	long long         reuse_paints         = 0;    // Lit paints that kept levels,
	double            reuse_px_fresh       = 0;    // the pixels they lit afresh,
	double            reuse_px_clip        = 0;    // and their clips.
	Clock::time_point last_report;
	int               game_width     = 0;    // Of the last full paint.
	int               game_height    = 0;
	bool              warned_backend = false;

	Shaded_light();
	Shaded_backend           backend();
	bool                     setup_buffers(Image_window8& win);
	void                     read_config();
	void                     read_sliders();
	void                     run_debug_hooks();
	void                     load_table();
	Shaded_volume            volume_for(const Game_object& obj) const;
	const Shaded_silhouette& silhouette_for(Shape_frame& shape, int xoff, int yoff, int skip_from);
	Shaded_light_entry       find_row(int shape, int frame, int brightness, Shaded_light_row& row) const;
	// The glow row of an object that is not a light source, if it has one.
	bool find_glow(int shape, int frame, Shaded_light_entry& entry, Shaded_light_row& row) const;
	bool hidden_row(int shape, int frame) const;
	void gather_lights();
	void find_covers();
	void add_light(
			const Game_object& source, const Game_object& owner, const Shaded_light_entry& entry, Shaded_light_row row,
			bool carried);
	void                  shift(int dx, int dy);
	std::array<float, 48> slider_values() const;
	bool                  load_weather_refs();
	bool                  prepare_weather();
	void                  prepare_weather_pass();
	void                  update_sun_clock();
	void                  update_moons();
	void                  finish_moon_params();
	void                  prepare_moon_pass();
	void                  finish_sun_params();
	void                  flash_pass(const Shaded_rect& r);
	void                  end_flash();
	int                   light_pass(
							  const Shaded_rect& r, uint8_t* levels, bool threaded, unsigned char* frame = nullptr,
							  const Shaded_shadow_set* shadows = nullptr, uint8_t* shadow_out = nullptr, const Shaded_weather_set* weather = nullptr,
							  const Shaded_weather_out* wout = nullptr, const uint8_t* fresh = nullptr);
	void     run_bands(int bands, const std::function<void(int)>& job);
	bool     shadow_pass(const Shaded_rect& r, Shaded_shadow_set& set, bool threaded, bool use_cache, Shadow_stats& stats);
	void     check_shadows(const Shaded_rect& r);
	void     check_weather(const Shaded_rect& r);
	void     verify_paint();
	void     update_record_blocks(int gw, int gh, bool threaded);
	uint64_t record_hash(const Shaded_rect& r) const;
	std::vector<uint64_t>     record_blocks_under(const Shaded_rect& r) const;
	Shadow_key                light_key(const Shaded_light_record& l) const;
	uint64_t                  levels_key() const;
	bool                      plan_relight(bool reuse_wanted, int gw, int gh);
	void                      remember_lit(bool valid, int gw, int gh);
	const Shadow_cache_entry* older_map(
			const Shadow_key& key, const Shaded_shadow_map& m, const Shaded_rect& lr, int gw, int gh) const;
	void retrace_changes(
			const Shadow_cache_entry& older, const Shaded_light_record& l, const Shaded_rect& lr, Shaded_shadow_set& set,
			Shaded_shadow_map& m, Shadow_stats& stats);
	bool load_refs();
	void set_lit(bool on);
	void build_lut(uint8_t* lut) const;
	void dump(Image_window8& win, int number, bool view, bool full);
	void write_lighting_info(std::ostream& info);
	void report_timing() const;
};

// Writes 8-bit RGB (or 16-bit big-endian grey) rows as a PNG; false on
// failure or when built without PNG support.
bool Shaded_write_png(const std::string& path, int w, int h, bool grey16, const std::vector<unsigned char>& data);

#endif
