// SPDX-License-Identifier: GPL-2.0-or-later
// Source: britannia-relit/britannia-relit, tag v0.3.2, commit 735b384, GPL-2.0-or-later.
// changed from v0.3.2: remains_profile is gone: the "relief ground" rows of hd_lights.txt.
#pragma once
#include "scenery-depth.h"

namespace relit {
	inline void remains_depth(
			const uint8* pixels, int stride, int w, int h, Relief kind, int frame, const uint8* palette,
			const std::vector<float>& d, std::vector<float>& z) {
		const int  pitch = w + 2;
		const bool turn  = frame & 32;
		const auto unit  = [](float t) {
            return std::clamp(t, 0.f, 1.f);
		};
		const auto arc = [&](float t) {
			return std::sqrt(unit(1.f - t * t));
		};
		for (int y = 0; y < h; ++y) {
			for (int x = 0; x < w; ++x) {
				const int p = (y + 1) * pitch + x + 1;
				if (!d[p]) {
					continue;
				}
				const float u     = (turn ? y + .5f : x + .5f) / (turn ? h : w);
				const float v     = (turn ? x + .5f : y + .5f) / (turn ? w : h);
				const int   ink   = pixels[y * stride + x];
				const auto* c     = palette && ink < 224 ? palette + ink * 3 : nullptr;
				const float light = c ? (c[0] + 2 * c[1] + c[2]) / 1020.f : .45f;
				const float edge  = d[p] - 1.f;
				const float round = arc(1.f - unit(edge * .32f));
				const float bevel = unit(1.7f * edge);
				float       rise  = 0.f;
				switch (kind) {
				case Relief::SmallSkull: {
					// Round the vault, taper the jaw and recess the painted
					// sockets. These skulls are much smaller than BG shape 418.
					const float vault = arc((v - .34f) * 1.8f);
					rise              = round * (1.3f + 3.15f * vault + 2.1f * (light - .45f));
					break;
				}
				case Relief::Skeleton: {
					// Raise the cage across the separate painted ribs without
					// filling the spaces between them. The third pose is human.
					const bool  human = (frame & 31) == 2;
					const float a = u - (human ? .64f : .45f), b = v - (human ? .34f : .32f);
					const float ribs = arc((a + b) * 3.6f) * arc((a - b) * 2.3f);
					rise             = (1.3f + 2.3f * light) * round + (ink ? .45f + 3.f * ribs : 0.f);
					break;
				}
				case Relief::Limb:
					rise = (3.15f + 1.4f * light) * round + .9f * unit((edge - 2.f) / 3.f);
					break;
				case Relief::Rubble: {
					// The dark lines are contacts between stones, including
					// the interior of a pile with no transparent gaps.
					const float pile = unit(edge / 8.f);
					rise             = 2.7f * pile + bevel * (ink ? 1.1f + 3.4f * light : 0.f);
					break;
				}
				case Relief::Shard:
					rise = bevel * (.6f + .95f * light) + (ink ? .4f * (1.f - v) : 0.f);
					break;
				case Relief::Scrap:
					rise = (1.6f + light) * round + (ink ? .3f : 0.f);
					break;
				default:
					break;
				}
				z[p] = std::max(0.f, rise);
			}
		}
	}
}    // namespace relit
