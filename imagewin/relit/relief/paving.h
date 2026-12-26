// SPDX-License-Identifier: GPL-2.0-or-later
// Source: britannia-relit/britannia-relit, tag v0.3.2, commit 735b384, GPL-2.0-or-later.
// changed from v0.3.2: plank_object and floor_tag (with carpet_tile, plank_tile and paving_tag) are lookups in the "relief plank"
// and "relief floor" rows of hd_lights.txt.
#pragma once
#include "relit/gbuffer.h"
#include "table.h"

#include <algorithm>
#include <cmath>

namespace relit {
	// Temporary normal-plane tag for non-emissive floors. The
	// upload pass strips it before the shader interprets the finish byte.
	constexpr uint8 plank_tag  = 191;
	constexpr uint8 carpet_tag = 190;
	constexpr uint8 cobble_tag = 189;

	inline bool carpet_ink(uint32 normal) {
		return (normal >> 16) == (unsigned(carpet_tag) << 8);
	}

	// Floor sheets mix boards with marble, stone, ice and empty frames. The high frame bit mirrors the same boards.
	// changed from v0.3.2: the 'relief plank' rows, not a switch on shape numbers.
	inline bool plank_object(int shape, int frame) {
		return relief_rows().flag(Relief_family::Plank, shape, frame);
	}

	inline bool plank_top(uint32 g) {
		const unsigned flags = (g >> 16) & 255;
		return flags == Gbuf::Ground || flags == Gbuf::Face_top || flags == Gbuf::Floating;
	}

	inline bool plank_ink(uint32 normal) {
		return (normal >> 16) == (unsigned(plank_tag) << 8);
	}

	inline bool cobble_ink(uint32 normal) {
		return (normal >> 16) == (unsigned(cobble_tag) << 8);
	}

	// Black Gate flat tiles. Carry the profile through clipping and terrain
	// draping in the kind byte of non-emissive ground normals. Strip it in
	// the upload copy before lighting. The actual surface and Z are untouched.
	enum class Paver : uint8 {
		None = 0,
		Slab = 192,
		JointY,
		JointX,
		JointXY,
		JointDown,
		JointUp,
		Block,
		RimDown,
		RimUp,
		CutNE,
		CutSE,
		CutNW,
		CutSW
	};

	static_assert(
			int(Paver::Slab) == 192 && int(Paver::CutSW) == 204 && plank_tag == 191 && carpet_tag == 190 && cobble_tag == 189,
			"relief_floor_names (relief/table.h) must match the finish tags");

	// The finish tag of a flat tile, in the top byte of its normals, or 0. Both games use shape 24 for cobbles; Black
	// Gate's sculpted curb profiles are kept apart from the road surface between them.
	// changed from v0.3.2: the 'relief floor' rows of the game's section, not a switch on shape numbers.
	inline uint32 floor_tag(int shape, int frame) {
		const int tag = relief_rows().value(Relief_family::Floor, shape, frame);
		return tag < 0 ? 0u : uint32(tag) << 24;
	}

	inline Paver paving_profile(uint32 g, uint32 normal) {
		const auto tag = Paver(normal >> 24);
		return tag >= Paver::Slab && tag <= Paver::CutSW && !(normal & 0xff0000u) && (g & 0xffffff00u) == Gbuf::ground_pixel
					   ? tag
					   : Paver::None;
	}

	// Blades and bits of earth are painted into the broken and diagonal
	// curbs. Only the neutral stones get the curb profile.
	inline bool curb_grass(Paver k, int index) {
		return k >= Paver::Block && k <= Paver::RimUp && index >= 167 && index <= 175;
	}

	// The original slabs span multiple tiles. Only the drawn joints receive
	// grooves. Curb blocks have a dark joint at the left and bottom edges.
	inline float paving_height(Paver k, int x, int y, int index, float road) {
		using P       = Paver;
		const int   u = x & 7, v = y & 7;
		const float grit = std::clamp((road - 1.35f) * .38f, -.35f, .35f);
		if (k == P::Block) {
			if (index < 120 || index > 135) {
				return road;    // Chips exposing earth.
			}
			const int       edge      = std::min({u, 8 - u, v + 1, 7 - v});
			constexpr float profile[] = {2.1f, 3.2f, 4.2f, 4.75f, 5.f};
			return profile[edge] + grit;
		}
		if (k >= P::CutNE) {
			// The curb turns diagonally. Preserve the road half of the tile.
			const int side = k == P::CutNE ? u - v : k == P::CutSE ? u + v - 7 : k == P::CutNW ? 7 - u - v : v - u;
			if (side <= -2) {
				return road;
			}
			return (side == -1 ? 1.85f : side == 0 ? 2.8f : side == 1 ? 4.1f : side == 2 ? 4.9f : 4.35f) + grit;
		}
		if ((k == P::RimDown || k == P::RimUp) && (index < 120 || index > 135)) {
			return road;
		}
		int seam = 8;
		if (k == P::JointX || k == P::JointXY) {
			seam = 7 - u;
		}
		if (k == P::JointY || k == P::JointXY) {
			seam = std::min(seam, 7 - v);
		}
		if (k == P::JointDown || k == P::RimDown) {
			seam = std::abs(u - v);
		}
		if (k == P::JointUp || k == P::RimUp) {
			seam = std::abs(u + v - 7);
		}
		if (k == P::RimDown || k == P::RimUp) {
			constexpr float diagonal[] = {2.25f, 3.1f, 4.1f, 4.7f, 5.f};
			return diagonal[std::min(4, seam)] + grit;
		}
		return (seam == 0 ? 2.5f : seam == 1 ? 3.45f : 4.f) + grit;
	}
}    // namespace relit
