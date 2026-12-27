// SPDX-License-Identifier: GPL-2.0-or-later
// Source: britannia-relit/britannia-relit, tag v0.3.2, commit 735b384, GPL-2.0-or-later.
// changed from v0.3.2: profile_for, building_profile, surface_decal and spectral_shape read the "relief" rows; the giant tree and
// the gold scatter are not ported.
#pragma once
#include "game.h"
#include "relit/hdlights.h"
#include "shapeid.h"
#include "shapevga.h"
#include "table.h"

#include <cstdio>
#include <cstdlib>

#include "creature-frame.h"

namespace relit {
	// Dust and soot are painted as colour over the surface behind them. changed from v0.3.2: the 'relief decal' rows.
	inline bool surface_decal(int shape) {
		return relief_rows().flag(Relief_family::Decal, shape, 0);
	}

	// Ghosts that can be made entirely of palette transforms need a body even without opaque ink.
	// changed from v0.3.2: the 'relief spectral' rows.
	inline bool spectral_shape(int shape) {
		return relief_rows().flag(Relief_family::Spectral, shape, 0);
	}

	// Resolve only known loose objects. Stone material is shared with cliffs, paved ground and building parts whose
	// seams must stay aligned.
	// changed from v0.3.2: the shape and frame lists are the 'relief ground' and 'relief late' rows of the game's section
	// of hd_lights.txt. The body-shape test between them stays: it is the engine's own flag, not a shape number.
	inline Relief profile_for(int shape, int frame, const Shape_info& info) {
		if (const auto early = relief_rows().relief(Relief_family::Ground, shape, frame); early != Relief::None) {
			return early;
		}
		if (info.is_body_shape()) {
			return Relief::Prone;
		}
		return relief_rows().relief(Relief_family::Late, shape, frame);
	}

	// Material tags cover both games' wall sets. Select the smaller timber families individually: the same finish also
	// appears on chairs, tables and bookshelves.
	// changed from v0.3.2: which shapes are doors, fences, pillars and the like is the 'relief building' rows. A shape
	// with no row takes its profile from the finish the lights file gives it, as upstream's default branch did.
	inline Relief building_profile(int shape, int frame, const Gbuf_stamp& box) {
		if ((box.material & 15) == Gbuf::Cave && box.zb > box.za && !(box.flags & (Gbuf::Actor | Gbuf::Door | Gbuf::Ground))) {
			return Relief::CaveRock;
		}
		if (box.mode != Gbuf_stamp::Box || box.zb <= box.za || (box.material & 15) != Gbuf::Solid
			|| (box.flags & (Gbuf::Actor | Gbuf::Ground)) || box.ramp || box.snap_top) {
			return Relief::None;
		}
		if (box.flags & Gbuf::Door) {
			return Relief::Door;
		}
		const int listed = relief_rows().value(Relief_family::Building, shape, frame);
		if (listed >= 0) {
			return Relief(listed);
		}
		// Hd_object_table marks non-emitting solid faces in Object_stamp.
		if (box.glow_kind == Hd_object_table::Masonry) {
			return Relief::Fortress;
		}
		return box.glow_kind == Hd_object_table::Wall ? Relief::Wall : Relief::None;
	}

	inline const CreatureDepth* ground_map(const Game_object* obj, const Gbuf_stamp& box) {
		const int shape = obj->get_shapenum(), frame = obj->get_framenum();
		auto      kind = profile_for(shape, frame, obj->get_info());
		if (kind == Relief::None) {
			kind = building_profile(shape, frame, box);
		}
		if (kind == Relief::None || obj->as_actor()) {
			return nullptr;
		}
		Shape_frame* art = obj->get_shape();
		if (!art || !art->is_rle()) {
			return nullptr;
		}
		const int first = obj->is_translucent() && !obj->get_palette_transform()
								  ? 255 - int(Shape_manager::get_instance()->get_xforms_cnt())
								  : 255;

		struct Entry {
			const void*   data;
			Relief        kind;
			int           first, nominal;
			CreatureDepth map;
		};

		// The same rock can be exposed on either side, or embedded on both.
		const int joins = kind == Relief::CaveRock ? int(box.joined_east) + 2 * int(box.joined_south) : 0;
		static std::unordered_map<const Shape_frame*, Entry> variants[4];
		auto&                                                cache   = variants[joins];
		auto                                                 it      = cache.find(art);
		const int                                            nominal = box.zb - box.za;
		if (it == cache.end() || it->second.data != art->get_data() || it->second.kind != kind || it->second.first != first
			|| it->second.nominal != nominal) {
			if (cache.size() >= 512) {
				cache.clear();
			}
			const auto* palette = scenery_name(kind) ? Game_window::get_instance()->get_win()->get_albedo_palette() : nullptr;
			auto        m       = creature_map(art, box.xb - box.xa, box.yb - box.ya, nominal, kind, first, frame, palette, joins);
			if (kind == Relief::Crown && m.peak > nominal && nominal > 0) {
				// Keep the rooted frame below the separate upper branches.
				for (auto& h : m.height) {
					h = uint8((h * nominal + m.peak / 2) / m.peak);
				}
				m.peak = nominal;
			}
			if (std::getenv("VR_TRACE_RELIEF")) {
				std::fprintf(
						stderr, "VR relief %d:%d %dx%d visible %d peak %d nominal %d %s\n", shape, frame, m.w, m.h, m.opaque,
						m.peak, nominal, scenery_name(kind) ? scenery_name(kind) : "sprite");
			}
			it = cache.insert_or_assign(art, Entry{art->get_data(), kind, first, nominal, std::move(m)}).first;
		}
		return it->second.map.opaque ? &it->second.map : nullptr;
	}

	struct GroundScope {
		CreaturePose old = ground_pose;

		GroundScope(Game_object* obj, const Gbuf_stamp& box, int x, int y, bool enabled = true) {
			if (!enabled) {
				return;
			}
			ground_pose          = {};
			const int shape      = obj->get_shapenum();
			ground_pose.spectral = spectral_shape(shape);
			if (box.flags & Gbuf::Actor) {
				return;
			}
			if (surface_decal(shape)) {
				ground_pose.decal = true;
				return;
			}
			if (auto* map = ground_map(obj, box)) {
				auto* art   = obj->get_shape();
				ground_pose = {map, x - art->get_xleft(), y - art->get_yabove()};
			}
		}

		~GroundScope() {
			ground_pose = old;
		}
	};
}    // namespace relit
