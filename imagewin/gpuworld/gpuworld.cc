/*
 *  gpuworld.cc - See gpuworld.h.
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
 *  Pass sequence and bindings: Britannia Relit's imagewin/lightrender.cc
 *  (Copyright (C) 2026 Britannia Relit, GPL-2.0-or-later, commit
 *  f2fdb21680d1b3383d1d5e1d78c749745df64479).  See gpuworld.h.
 */
#ifdef HAVE_CONFIG_H
#	include <config.h>
#endif
#include "gpuworld.h"
#if SDL_VERSION_ATLEAST(3, 4, 0)
#	include <algorithm>
#	include <array>
#	include <cmath>
#	include <cstdlib>
#	include <cstring>
#	include <iostream>
#	include "gpuworld_layout.h"
#	include "gpuworld_shaders.h"
using namespace Gpu_world_core;

struct Gpu_world::Resources {
	using Tex                                       = SDL_GPUTexture*;
	SDL_GPUSampler *                        sampler = nullptr, *lut_sampler = nullptr;    // Nearest; linear for the look.
	SDL_GPUShader*                          vertex = nullptr;
	std::array<SDL_GPUGraphicsPipeline*, Gpu_world_shaders::program_count> pipelines{};    // Gpu_world_shaders::Program order.
	Tex                                     index = nullptr, surface = nullptr, normal = nullptr, palette = nullptr;
	Tex                                     fx = nullptr, glass = nullptr, zero = nullptr, zero_r8 = nullptr, lut = nullptr;
	std::array<Tex, max_occ_passes>         occ{}, blur{};
	Tex                                     lit = nullptr, final_tex = nullptr;
	Tex                                     ao = nullptr, ao_blur = nullptr, glow = nullptr, roof = nullptr;
	std::array<Tex, 4>                      bloom{};    // Half, half, quarter, quarter size.
	uint64_t                                roof_serial = 0;    // The map in roof (0: none yet).
	SDL_GPUTransferBuffer*                  upload       = nullptr;
	Uint32                                  upload_size  = 0;
	bool                                    planes_valid = false;    // Every row of the planes has been sent once.
	uint64_t                                lut_serial   = 0;        // The table in lut (0: the placeholder).
	int                                     lut_size     = 0;
	// The uniform blocks of the last frame drawn: a frame with the same blocks, no new rows, palette or table
	// leaves the output texture as it is (the tier renders on events, not on a timer).
	std::vector<float>     last_frame, last_lights, last_scene, last_prints;
	bool                   drawn = false;
	Gpu_world_shaders::Set shaders;
};

namespace {
	constexpr SDL_GPUTextureFormat rgba8   = SDL_GPU_TEXTUREFORMAT_R8G8B8A8_UNORM;
	constexpr SDL_GPUTextureFormat rgba16f = SDL_GPU_TEXTUREFORMAT_R16G16B16A16_FLOAT;

	size_t Align(size_t n) {
		return (n + 255) & ~size_t(255);
	}

	SDL_GPUTexture* Make_texture(
			SDL_GPUDevice* dev, SDL_GPUTextureFormat f, int w, int h, bool target, int depth = 1,
			SDL_GPUTextureType type = SDL_GPU_TEXTURETYPE_2D) {
		const SDL_GPUTextureUsageFlags usage = SDL_GPU_TEXTUREUSAGE_SAMPLER | (target ? SDL_GPU_TEXTUREUSAGE_COLOR_TARGET : 0);
		if (!SDL_GPUTextureSupportsFormat(dev, f, type, usage)) {
			SDL_SetError("GPU texture format unsupported");
			return nullptr;
		}
		SDL_GPUTextureCreateInfo ti{};
		ti.type                 = type;
		ti.format               = f;
		ti.usage                = usage;
		ti.width                = static_cast<Uint32>(std::max(w, 1));
		ti.height               = static_cast<Uint32>(std::max(h, 1));
		ti.layer_count_or_depth = static_cast<Uint32>(depth);
		ti.num_levels           = 1;
		return SDL_CreateGPUTexture(dev, &ti);
	}
}    // namespace

Gpu_world::Gpu_world(SDL_Renderer* renderer) : renderer_(renderer) {}

Gpu_world::~Gpu_world() {
	destroy();
}

const char* Gpu_world::driver() const {
	return device_ ? SDL_GetGPUDeviceDriver(device_) : "none";
}

void Gpu_world::fail(const std::string& why) {
	if (state() != State::failed) {
		error_ = why;
		state_.store(State::failed, std::memory_order_release);
	}
}

bool Gpu_world::create() {
	if (!renderer_) {
		fail("no renderer");
		return false;
	}
	device_ = SDL_GetGPURendererDevice(renderer_);
	if (!device_) {
		fail("the renderer has no GPU device");
		return false;
	}
	res_          = std::make_unique<Resources>();
	res_->shaders = Gpu_world_shaders::select(device_);
	if (!res_->shaders) {
		fail("no shader format for this device");
		return false;
	}
	const char* driver_name = SDL_GetGPUDeviceDriver(device_);
	// SDL's Metal backend through 3.4.22 ignores pixels_per_row (as in scalefx_gpu.h).
	tight_rows_ = driver_name && SDL_strcmp(driver_name, "metal") == 0 && SDL_GetVersion() <= SDL_VERSIONNUM(3, 4, 22);
	SDL_GPUSamplerCreateInfo si{};
	si.min_filter = si.mag_filter = SDL_GPU_FILTER_NEAREST;
	si.mipmap_mode                = SDL_GPU_SAMPLERMIPMAPMODE_NEAREST;
	si.address_mode_u = si.address_mode_v = si.address_mode_w = SDL_GPU_SAMPLERADDRESSMODE_CLAMP_TO_EDGE;
	res_->sampler                                             = SDL_CreateGPUSampler(device_, &si);
	if (!res_->sampler) {
		fail(SDL_GetError());
		return false;
	}
	si.min_filter = si.mag_filter = SDL_GPU_FILTER_LINEAR;
	res_->lut_sampler             = SDL_CreateGPUSampler(device_, &si);
	if (!res_->lut_sampler) {
		fail(SDL_GetError());
		return false;
	}
	// NOLINTNEXTLINE(clang-diagnostic-old-style-cast): the cast is inside SDL's macro.
	worker_ = SDL_CreateThread(&Gpu_world::worker_main, "relit-pipelines", this);
	if (!worker_) {
		fail(std::string("worker thread: ") + SDL_GetError());
		return false;
	}
	return true;
}

int SDLCALL Gpu_world::worker_main(void* self) {
	static_cast<Gpu_world*>(self)->build_pipelines();
	return 0;
}

// The worker: the shaders and the four pipelines.  SDL_GPU resource creation may run off the main thread.
void Gpu_world::build_pipelines() {
	const Uint64 t0 = SDL_GetTicks();
	if (const char* forced = std::getenv("EXULT_RELIT_FAIL"); forced && std::strcmp(forced, "pipeline") == 0) {
		fail("EXULT_RELIT_FAIL=pipeline");
		return;
	}
	using namespace Gpu_world_shaders;
	Resources& r = *res_;
	r.vertex     = ScaleFX::Shaders::create(device_, r.shaders.vertex, SDL_GPU_SHADERSTAGE_VERTEX, 0, 0);
	if (!r.vertex) {
		fail(std::string("vertex shader: ") + SDL_GetError());
		return;
	}
	const SDL_GPUTextureFormat targets[program_count] = {rgba8, rgba8, rgba16f, rgba8, rgba8, rgba16f, rgba16f};
	for (int i = 0; i < program_count; i++) {
		if (cancel_.load()) {
			fail("cancelled");
			return;
		}
		if (!r.shaders.fragment[i].bytes) {
			continue;    // The look's shaders (ao, glow, bloom) are not in this format yet: the passes are skipped.
		}
		SDL_GPUShader* fs = ScaleFX::Shaders::create(
				device_, r.shaders.fragment[i], SDL_GPU_SHADERSTAGE_FRAGMENT, sampler_counts[i], uniform_buffers);
		if (!fs) {
			fail(std::string("fragment shader ") + std::to_string(i) + ": " + SDL_GetError());
			return;
		}
		SDL_GPUColorTargetDescription ct{};
		ct.format = targets[i];
		SDL_GPUGraphicsPipelineCreateInfo pi{};
		pi.vertex_shader                         = r.vertex;
		pi.fragment_shader                       = fs;
		pi.primitive_type                        = SDL_GPU_PRIMITIVETYPE_TRIANGLELIST;
		pi.target_info.color_target_descriptions = &ct;
		pi.target_info.num_color_targets         = 1;
		pi.rasterizer_state.fill_mode            = SDL_GPU_FILLMODE_FILL;
		pi.rasterizer_state.cull_mode            = SDL_GPU_CULLMODE_NONE;
		r.pipelines[size_t(i)]                   = SDL_CreateGPUGraphicsPipeline(device_, &pi);
		SDL_ReleaseGPUShader(device_, fs);
		if (!r.pipelines[size_t(i)]) {
			fail(std::string("pipeline ") + std::to_string(i) + ": " + SDL_GetError());
			return;
		}
	}
	compile_ms_ = static_cast<int>(SDL_GetTicks() - t0);
	state_.store(State::ready, std::memory_order_release);
	// Logged here, not at the next paint: a modal scene can hold paints back for a long time.
	// Flushed: the tests read the log of runs that can end in std::_Exit.
	std::cout << "RELIT: ready in " << compile_ms_ << " ms (" << SDL_GetGPUDeviceDriver(device_) << ")"
			  << std::endl;    // NOLINT(performance-avoid-endl)
}

void Gpu_world::release_resources() {
	if (!res_ || !device_) {
		return;
	}
	if (renderer_) {
		SDL_FlushRenderer(renderer_);
	}
	if (result_) {
		SDL_DestroyTexture(result_);
		result_ = nullptr;
	}
	Resources& r    = *res_;
	auto       drop = [&](SDL_GPUTexture*& t) {
        if (t) {
            SDL_ReleaseGPUTexture(device_, t);
        }
        t = nullptr;
	};
	for (SDL_GPUTexture** t :
		 {&r.index, &r.surface, &r.normal, &r.palette, &r.fx, &r.glass, &r.zero, &r.zero_r8, &r.lut, &r.lit, &r.final_tex, &r.ao,
		  &r.ao_blur, &r.glow, &r.roof}) {
		drop(*t);
	}
	for (auto& t : r.bloom) {
		drop(t);
	}
	r.roof_serial = 0;
	for (auto& t : r.occ) {
		drop(t);
	}
	for (auto& t : r.blur) {
		drop(t);
	}
	if (r.upload) {
		SDL_ReleaseGPUTransferBuffer(device_, r.upload);
	}
	r.upload       = nullptr;
	r.upload_size  = 0;
	r.planes_valid = false;
	r.lut_serial   = 0;
	r.lut_size     = 0;
}

void Gpu_world::reap() {
	if (worker_ && state() != State::building) {
		SDL_WaitThread(worker_, nullptr);    // Returns at once: the worker set the state as its last step.
		worker_ = nullptr;
	}
}

void Gpu_world::destroy() {
	cancel_.store(true);
	if (worker_) {
		SDL_WaitThread(worker_, nullptr);
		worker_ = nullptr;
	}
	if (res_ && device_) {
		release_resources();
		Resources& r = *res_;
		for (auto*& p : r.pipelines) {
			if (p) {
				SDL_ReleaseGPUGraphicsPipeline(device_, p);
			}
			p = nullptr;
		}
		if (r.vertex) {
			SDL_ReleaseGPUShader(device_, r.vertex);
		}
		r.vertex = nullptr;
		if (r.sampler) {
			SDL_ReleaseGPUSampler(device_, r.sampler);
		}
		r.sampler = nullptr;
		if (r.lut_sampler) {
			SDL_ReleaseGPUSampler(device_, r.lut_sampler);
		}
		r.lut_sampler = nullptr;
	}
	res_.reset();
	device_ = nullptr;
	width_ = height_ = 0;
}

// The textures for a width x height game image, and the one-off placeholders.
bool Gpu_world::resize(int w, int h) {
	release_resources();
	Resources& r = *res_;
	width_       = w;
	height_      = h;
	r.index      = Make_texture(device_, SDL_GPU_TEXTUREFORMAT_R8_UNORM, w, h, false);
	r.surface    = Make_texture(device_, rgba8, w, h, false);
	r.normal     = Make_texture(device_, rgba8, w, h, false);
	r.palette    = Make_texture(device_, rgba8, 256, 2, false);
	// "None" layers: 255 in the effects and glass planes is "no effect"; the rest zero.  (Whole size: a read
	// past a 1x1 texture is 0, which is not "none".)
	r.fx      = Make_texture(device_, SDL_GPU_TEXTUREFORMAT_R8_UNORM, w, h, false);
	r.glass   = Make_texture(device_, SDL_GPU_TEXTUREFORMAT_R8_UNORM, w, h, false);
	r.zero    = Make_texture(device_, rgba8, 1, 1, false);
	r.zero_r8 = Make_texture(device_, SDL_GPU_TEXTUREFORMAT_R8_UNORM, 1, 1, false);
	r.lut     = Make_texture(device_, rgba8, 1, 1, false, 1, SDL_GPU_TEXTURETYPE_3D);
	for (int i = 0; i < max_occ_passes; i++) {
		r.occ[size_t(i)]  = Make_texture(device_, rgba8, w, h, true);
		r.blur[size_t(i)] = Make_texture(device_, rgba8, w, h, true);
	}
	r.lit       = Make_texture(device_, rgba16f, w, h, true);
	r.final_tex = Make_texture(device_, rgba8, w, h, true);
	// Ambient occlusion, then the glow and its halo in floating point so bright light stays bright (half and quarter size).
	r.ao                = Make_texture(device_, rgba8, w, h, true);
	r.ao_blur           = Make_texture(device_, rgba8, w, h, true);
	const int half_w    = (w + 1) / 2, half_h = (h + 1) / 2, quarter_w = (w + 3) / 4, quarter_h = (h + 3) / 4;
	r.glow              = Make_texture(device_, rgba16f, half_w, half_h, true);
	r.bloom[0]          = Make_texture(device_, rgba16f, half_w, half_h, true);
	r.bloom[1]          = Make_texture(device_, rgba16f, half_w, half_h, true);
	r.bloom[2]          = Make_texture(device_, rgba16f, quarter_w, quarter_h, true);
	r.bloom[3]          = Make_texture(device_, rgba16f, quarter_w, quarter_h, true);
	r.roof              = Make_texture(device_, rgba8, roof_map_w, 2 * roof_map_h, false);
	bool ok     = r.index && r.surface && r.normal && r.palette && r.fx && r.glass && r.zero && r.zero_r8 && r.lut && r.lit
			  && r.final_tex && r.ao && r.ao_blur && r.glow && r.bloom[0] && r.bloom[1] && r.bloom[2] && r.bloom[3] && r.roof;
	for (int i = 0; i < max_occ_passes; i++) {
		ok = ok && r.occ[size_t(i)] && r.blur[size_t(i)];
	}
	if (!ok) {
		return false;
	}
	const size_t plane_bytes = (tight_rows_ ? size_t(w) : Align(size_t(w))) * size_t(h);
	// Per frame: index (1 byte a pixel), surface and normals (4), the palette (2 rows of 256 RGBA).
	const size_t                    row4  = tight_rows_ ? size_t(w) * 4 : Align(size_t(w) * 4);
	const size_t                    total = Align(plane_bytes) + 2 * Align(row4 * size_t(h)) + Align(size_t(256) * 4 * 2);
	SDL_GPUTransferBufferCreateInfo tbi{};
	tbi.usage = SDL_GPU_TRANSFERBUFFERUSAGE_UPLOAD;
	tbi.size  = static_cast<Uint32>(total);
	r.upload  = SDL_CreateGPUTransferBuffer(device_, &tbi);
	if (!r.upload) {
		return false;
	}
	r.upload_size = tbi.size;
	// The placeholders go up once.
	const size_t                    fx_row  = tight_rows_ ? size_t(w) : Align(size_t(w));
	const size_t                    tail_at = Align(fx_row * size_t(h));
	SDL_GPUTransferBufferCreateInfo ci{};
	ci.usage                  = SDL_GPU_TRANSFERBUFFERUSAGE_UPLOAD;
	ci.size                   = static_cast<Uint32>(tail_at + 1024);
	SDL_GPUTransferBuffer* tb = SDL_CreateGPUTransferBuffer(device_, &ci);
	if (!tb) {
		return false;
	}
	auto* p = static_cast<uint8_t*>(SDL_MapGPUTransferBuffer(device_, tb, false));
	if (!p) {
		SDL_ReleaseGPUTransferBuffer(device_, tb);
		return false;
	}
	std::memset(p, 0, ci.size);
	for (int y = 0; y < h; y++) {
		std::memset(p + fx_row * size_t(y), 255, size_t(w));
	}
	SDL_UnmapGPUTransferBuffer(device_, tb);
	SDL_FlushRenderer(renderer_);
	SDL_GPUCommandBuffer* cb = SDL_AcquireGPUCommandBuffer(device_);
	if (!cb) {
		SDL_ReleaseGPUTransferBuffer(device_, tb);
		return false;
	}
	SDL_GPUCopyPass* cp  = SDL_BeginGPUCopyPass(cb);
	auto             put = [&](SDL_GPUTexture* t, Uint32 offset, int tw, int th, Uint32 pixels_per_row, int d = 1) {
        SDL_GPUTextureTransferInfo src{};
        src.transfer_buffer = tb;
        src.offset          = offset;
        src.pixels_per_row  = pixels_per_row;
        src.rows_per_layer  = static_cast<Uint32>(th);
        SDL_GPUTextureRegion dst{};
        dst.texture = t;
        dst.w       = static_cast<Uint32>(tw);
        dst.h       = static_cast<Uint32>(th);
        dst.d       = static_cast<Uint32>(d);
        SDL_UploadToGPUTexture(cp, &src, &dst, false);
	};
	const Uint32 tail = static_cast<Uint32>(tail_at);
	put(r.fx, 0, w, h, static_cast<Uint32>(fx_row));
	put(r.glass, 0, w, h, static_cast<Uint32>(fx_row));
	put(r.zero, tail, 1, 1, 64);
	put(r.zero_r8, tail + 256, 1, 1, 256);
	put(r.lut, tail + 512, 1, 1, 64, 1);
	SDL_EndGPUCopyPass(cp);
	SDL_SubmitGPUCommandBuffer(cb);
	SDL_ReleaseGPUTransferBuffer(device_, tb);
	auto props = SDL_CreateProperties();
	SDL_SetNumberProperty(props, SDL_PROP_TEXTURE_CREATE_FORMAT_NUMBER, SDL_PIXELFORMAT_RGBA32);
	SDL_SetNumberProperty(props, SDL_PROP_TEXTURE_CREATE_ACCESS_NUMBER, SDL_TEXTUREACCESS_TARGET);
	SDL_SetNumberProperty(props, SDL_PROP_TEXTURE_CREATE_WIDTH_NUMBER, w);
	SDL_SetNumberProperty(props, SDL_PROP_TEXTURE_CREATE_HEIGHT_NUMBER, h);
	SDL_SetPointerProperty(props, SDL_PROP_TEXTURE_CREATE_GPU_TEXTURE_POINTER, r.final_tex);
	result_ = SDL_CreateTextureWithProperties(renderer_, props);
	SDL_DestroyProperties(props);
	if (!result_) {
		return false;
	}
	SDL_SetTextureBlendMode(result_, SDL_BLENDMODE_NONE);
	SDL_SetTextureScaleMode(result_, SDL_SCALEMODE_NEAREST);
	return true;
}

// Makes the 3D texture of a look table (RGBA8, red fastest as the .cube order has it) and records its upload in cp.
bool Gpu_world::upload_lut(SDL_GPUCopyPass* cp, const Lut_core::Table& lut) {
	Resources&      r   = *res_;
	const int       n   = lut.size;
	SDL_GPUTexture* tex = Make_texture(device_, rgba8, n, n, false, n, SDL_GPU_TEXTURETYPE_3D);
	if (!tex) {
		return false;
	}
	const size_t                    row_bytes = tight_rows_ ? size_t(n) * 4 : Align(size_t(n) * 4);
	SDL_GPUTransferBufferCreateInfo ti{};
	ti.usage                  = SDL_GPU_TRANSFERBUFFERUSAGE_UPLOAD;
	ti.size                   = static_cast<Uint32>(row_bytes * size_t(n) * size_t(n));
	SDL_GPUTransferBuffer* tb = SDL_CreateGPUTransferBuffer(device_, &ti);
	auto*                  p  = tb ? static_cast<uint8_t*>(SDL_MapGPUTransferBuffer(device_, tb, false)) : nullptr;
	if (!p) {
		if (tb) {
			SDL_ReleaseGPUTransferBuffer(device_, tb);
		}
		SDL_ReleaseGPUTexture(device_, tex);
		return false;
	}
	std::memset(p, 0, ti.size);
	for (int z = 0; z < n; z++) {
		for (int y = 0; y < n; y++) {
			uint8_t* row = p + (size_t(z) * size_t(n) + size_t(y)) * row_bytes;
			for (int x = 0; x < n; x++) {
				const float* v = &lut.rgb[((size_t(z) * size_t(n) + size_t(y)) * size_t(n) + size_t(x)) * 3];
				for (int c = 0; c < 3; c++) {
					row[x * 4 + c] = static_cast<uint8_t>(std::lround(std::clamp(v[c], 0.0f, 1.0f) * 255.0f));
				}
				row[x * 4 + 3] = 255;
			}
		}
	}
	SDL_UnmapGPUTransferBuffer(device_, tb);
	SDL_GPUTextureTransferInfo src{};
	src.transfer_buffer = tb;
	src.pixels_per_row  = static_cast<Uint32>(row_bytes / 4);
	src.rows_per_layer  = static_cast<Uint32>(n);
	SDL_GPUTextureRegion dst{};
	dst.texture = tex;
	dst.w = dst.h = dst.d = static_cast<Uint32>(n);
	SDL_UploadToGPUTexture(cp, &src, &dst, false);
	SDL_ReleaseGPUTransferBuffer(device_, tb);    // Freed once the upload has run.
	if (r.lut) {
		SDL_ReleaseGPUTexture(device_, r.lut);
	}
	r.lut        = tex;
	r.lut_serial = lut.serial;
	r.lut_size   = n;
	return true;
}

// Makes the roof map's texels (RGBA8, 192 wide, the roofs over the land) and records their upload in cp.
bool Gpu_world::upload_roof(SDL_GPUCopyPass* cp, const uint8_t* roof_map) {
	Resources&                      r         = *res_;
	const size_t                    row_bytes = tight_rows_ ? size_t(roof_map_w) * 4 : Align(size_t(roof_map_w) * 4);
	SDL_GPUTransferBufferCreateInfo ti{};
	ti.usage                  = SDL_GPU_TRANSFERBUFFERUSAGE_UPLOAD;
	ti.size                   = static_cast<Uint32>(row_bytes * size_t(2 * roof_map_h));
	SDL_GPUTransferBuffer* tb = SDL_CreateGPUTransferBuffer(device_, &ti);
	auto*                  p  = tb ? static_cast<uint8_t*>(SDL_MapGPUTransferBuffer(device_, tb, false)) : nullptr;
	if (!p) {
		if (tb) {
			SDL_ReleaseGPUTransferBuffer(device_, tb);
		}
		return false;
	}
	for (int y = 0; y < 2 * roof_map_h; y++) {
		std::memcpy(p + size_t(y) * row_bytes, roof_map + size_t(y) * size_t(roof_map_w) * 4, size_t(roof_map_w) * 4);
	}
	SDL_UnmapGPUTransferBuffer(device_, tb);
	SDL_GPUTextureTransferInfo src{};
	src.transfer_buffer = tb;
	src.pixels_per_row  = static_cast<Uint32>(row_bytes / 4);
	src.rows_per_layer  = static_cast<Uint32>(2 * roof_map_h);
	SDL_GPUTextureRegion dst{};
	dst.texture = r.roof;
	dst.w       = static_cast<Uint32>(roof_map_w);
	dst.h       = static_cast<Uint32>(2 * roof_map_h);
	dst.d       = 1;
	SDL_UploadToGPUTexture(cp, &src, &dst, false);
	SDL_ReleaseGPUTransferBuffer(device_, tb);    // Freed once the upload has run.
	return true;
}

bool Gpu_world::render(const Input& in) {
	if (!ready() || !in.index || !in.surface || !in.normals || in.width <= 0 || in.height <= 0) {
		return false;
	}
	Resources& r     = *res_;
	bool       first = false;
	if (in.width != width_ || in.height != height_ || !r.final_tex) {
		if (!resize(in.width, in.height)) {
			fail(std::string("textures: ") + SDL_GetError());
			return false;
		}
		first = true;
	}
	const int    w = width_, h = height_;
	const int    row0      = first || !r.planes_valid ? 0 : std::clamp(in.row0, 0, h);
	const int    row1      = first || !r.planes_valid ? h : std::clamp(in.row1, row0, h);
	const int    rows      = row1 - row0;
	const size_t row1b     = tight_rows_ ? size_t(w) : Align(size_t(w));
	const size_t row4b     = tight_rows_ ? size_t(w) * 4 : Align(size_t(w) * 4);
	const size_t off_index = 0, off_surface = Align(row1b * size_t(h)), off_normal = off_surface + Align(row4b * size_t(h)),
				 off_pal              = off_normal + Align(row4b * size_t(h));
	const Lut_core::Table* lut        = in.lut;
	const bool             lut_usable = lut && lut->valid() && in.lut_strength > 0 && lut->dmin[0] == 0.0f && lut->dmin[1] == 0.0f
							&& lut->dmin[2] == 0.0f && lut->dmax[0] == 1.0f && lut->dmax[1] == 1.0f && lut->dmax[2] == 1.0f;
	// The uniform blocks, and whether anything changed since the last frame drawn.
	Frame_params fp           = in.frame;
	fp.width                  = w;
	fp.height                 = h;
	fp.lut_mix                = lut_usable ? static_cast<float>(std::clamp(in.lut_strength, 0, 100)) / 100.0f : 0.0f;
	fp.lut_size               = lut_usable ? lut->size : 1;
	// A pass whose shader this device's format does not hold yet (DXIL until CI makes it) is skipped, and what reads its
	// result is told: no halo, no occlusion.
	const bool can_glow = r.pipelines[Gpu_world_shaders::glow] && r.pipelines[Gpu_world_shaders::bloom];
	const bool can_ao   = r.pipelines[Gpu_world_shaders::ao] != nullptr;
	fp.has_glow         = fp.has_glow && can_glow;
	if (!can_ao) {
		fp.look.ao = 0.0f;
	}
	const bool roof_upload = in.roof_map && in.roof_serial != r.roof_serial;
	const bool roof_in     = in.roof_map != nullptr && fp.has_roof_map;
	fp.has_roof_map        = roof_in;
	std::vector<Light> lights = in.lights;
	Select_lights(lights);
	fp.light_count = static_cast<int>(lights.size());
	Fill_frame(fp, blocks_);
	Fill_lights(lights, blocks_, fp.look.lamp_relit);
	const bool lut_upload = lut_usable && (lut->serial == 0 || lut->serial != r.lut_serial || lut->size != r.lut_size);
	if (!first && r.drawn && rows == 0 && !in.palette && !lut_upload && !roof_upload && blocks_.frame == r.last_frame
		&& blocks_.lights == r.last_lights && blocks_.scene == r.last_scene && blocks_.prints == r.last_prints) {
		cached_++;
		return true;
	}
	r.last_frame  = blocks_.frame;
	r.last_lights = blocks_.lights;
	r.last_scene  = blocks_.scene;
	r.last_prints = blocks_.prints;
	if (!SDL_FlushRenderer(renderer_)) {
		fail(std::string("flush: ") + SDL_GetError());
		return false;
	}
	auto* mapped = static_cast<uint8_t*>(SDL_MapGPUTransferBuffer(device_, r.upload, true));
	if (!mapped) {
		fail(std::string("map: ") + SDL_GetError());
		return false;
	}
	for (int y = row0; y < row1; y++) {
		const size_t src = size_t(y) * size_t(w);
		const size_t at  = size_t(y - row0);
		std::memcpy(mapped + off_index + at * row1b, in.index + src, size_t(w));
		std::memcpy(mapped + off_surface + at * row4b, in.surface + src * 4, size_t(w) * 4);
		std::memcpy(mapped + off_normal + at * row4b, in.normals + src * 4, size_t(w) * 4);
	}
	const bool send_palette = in.palette != nullptr;
	if (send_palette) {
		// 256 x 2 RGBA: both rows are the palette (the second is the "night" row Britannia Relit's shaders index).
		auto* pal = mapped + off_pal;
		for (int i = 0; i < 256; i++) {
			for (int c = 0; c < 3; c++) {
				pal[i * 4 + c]         = in.palette[3 * i + c];
				pal[(256 + i) * 4 + c] = in.palette[3 * i + c];
			}
			pal[i * 4 + 3] = pal[(256 + i) * 4 + 3] = 255;
		}
	}
	SDL_UnmapGPUTransferBuffer(device_, r.upload);
	SDL_GPUCommandBuffer* cb = SDL_AcquireGPUCommandBuffer(device_);
	if (!cb) {
		fail(std::string("command buffer: ") + SDL_GetError());
		return false;
	}
	auto upload = [&](SDL_GPUCopyPass* cp, SDL_GPUTexture* t, size_t offset, size_t row_bytes, int bpp, int y, int count, int tw) {
		SDL_GPUTextureTransferInfo src{};
		src.transfer_buffer = r.upload;
		src.offset          = static_cast<Uint32>(offset);
		src.pixels_per_row  = static_cast<Uint32>(row_bytes / size_t(bpp));
		src.rows_per_layer  = static_cast<Uint32>(count);
		SDL_GPUTextureRegion dst{};
		dst.texture = t;
		dst.y       = static_cast<Uint32>(y);
		dst.w       = static_cast<Uint32>(tw);
		dst.h       = static_cast<Uint32>(count);
		dst.d       = 1;
		SDL_UploadToGPUTexture(cp, &src, &dst, false);
	};
	SDL_GPUCopyPass* cp = SDL_BeginGPUCopyPass(cb);
	if (rows > 0) {
		upload(cp, r.index, off_index, row1b, 1, row0, rows, w);
		upload(cp, r.surface, off_surface, row4b, 4, row0, rows, w);
		upload(cp, r.normal, off_normal, row4b, 4, row0, rows, w);
	}
	if (send_palette) {
		upload(cp, r.palette, off_pal, 1024, 4, 0, 2, 256);
	}
	// The look's table as a 3D texture, made again only when the table changes.
	if (lut_upload) {
		if (!upload_lut(cp, *lut)) {
			SDL_EndGPUCopyPass(cp);
			SDL_CancelGPUCommandBuffer(cb);
			fail(std::string("look table: ") + SDL_GetError());
			return false;
		}
	}
	if (roof_upload) {
		if (!upload_roof(cp, in.roof_map)) {
			SDL_EndGPUCopyPass(cp);
			SDL_CancelGPUCommandBuffer(cb);
			fail(std::string("roof map: ") + SDL_GetError());
			return false;
		}
		r.roof_serial = in.roof_serial;
	}
	SDL_EndGPUCopyPass(cp);
	r.planes_valid       = true;
	const int occ_passes = Occlusion_passes(fp.light_count);
	auto      draw = [&](Gpu_world_shaders::Program program, SDL_GPUTexture* target, std::initializer_list<SDL_GPUTexture*> inputs,
                    float first_light, unsigned linear_slots = 0, float step_x = 0.0f, float step_y = 0.0f) {
        SDL_GPUColorTargetInfo ct{};
        ct.texture            = target;
        ct.load_op            = SDL_GPU_LOADOP_DONT_CARE;
        ct.store_op           = SDL_GPU_STOREOP_STORE;
        SDL_GPURenderPass* rp = SDL_BeginGPURenderPass(cb, &ct, 1, nullptr);
        if (!rp) {
            return false;
        }
        SDL_BindGPUGraphicsPipeline(rp, r.pipelines[size_t(program)]);
        SDL_GPUTextureSamplerBinding bind[16]{};
        size_t                       k = 0;
        for (SDL_GPUTexture* t : inputs) {
            bind[k] = {t, (linear_slots >> k & 1u) != 0 ? r.lut_sampler : r.sampler};
            k++;
        }
        SDL_BindGPUFragmentSamplers(rp, 0, bind, static_cast<Uint32>(k));
        Set_pass(blocks_, first_light, step_x, step_y);
        SDL_PushGPUFragmentUniformData(cb, 0, blocks_.frame.data(), static_cast<Uint32>(blocks_.frame.size() * 4));
        SDL_PushGPUFragmentUniformData(cb, 1, blocks_.lights.data(), static_cast<Uint32>(blocks_.lights.size() * 4));
        SDL_PushGPUFragmentUniformData(cb, 2, blocks_.scene.data(), static_cast<Uint32>(blocks_.scene.size() * 4));
        SDL_PushGPUFragmentUniformData(cb, 3, blocks_.prints.data(), static_cast<Uint32>(blocks_.prints.size() * 4));
        SDL_DrawGPUPrimitives(rp, 3, 1, 0, 0);
        SDL_EndGPURenderPass(rp);
        return true;
	};
	using namespace Gpu_world_shaders;
	bool           ok   = true;
	SDL_GPUTexture* roof = roof_in ? r.roof : r.zero;
	// Occlusion and blur per light group; occlusion inputs: 0 placeholder, 1 surface, 2 normals, 3 ceiling, 4 roof.
	for (int i = 0; i < occ_passes && ok; i++) {
		ok = draw(occlusion, r.occ[size_t(i)], {r.zero, r.surface, r.normal, r.zero, roof}, static_cast<float>(First_light(i)))
			 && draw(blur, r.blur[size_t(i)], {r.zero, r.occ[size_t(i)], r.surface, r.normal}, 0.0f);
	}
	SDL_GPUTexture* b[max_occ_passes];
	for (int i = 0; i < max_occ_passes; i++) {
		b[i] = i < occ_passes ? r.blur[size_t(i)] : r.zero;    // A pass not run is never read: the shader checks the light count.
	}
	// Ambient occlusion over a few tiles (and Felucca's shadow by night), blurred as the shadows are.  ao.frag: 0
	// placeholder, 1 surface, 2 normals, 3 ceiling, 4 roof.
	SDL_GPUTexture* ao_out = r.zero;
	if (can_ao && ok && (fp.look.ao > 0.0f || blocks_.at(Layout_Frame::moon2_color)[3] > 0.0f)) {
		ok     = draw(ao, r.ao, {r.zero, r.surface, r.normal, r.zero, roof}, 0.0f)
			 && draw(blur, r.ao_blur, {r.zero, r.ao, r.surface, r.normal}, 0.0f);
		ao_out = r.ao_blur;
	}
	// The glow (glow.frag: 0 placeholder, 1 index, 2 surface, 3 normals, 4 palette, 5 fx, 6 water mask) at half size, then
	// its halo: blurred across and down at half size, then again at quarter size for a wider spread.
	SDL_GPUTexture* halo_near = r.zero;
	SDL_GPUTexture* halo_far  = r.zero;
	if (ok && fp.has_glow && fp.look.bloom > 0.0f) {
		const float hw = 1.0f / static_cast<float>((w + 1) / 2), hh = 1.0f / static_cast<float>((h + 1) / 2);
		const float qh = 1.0f / static_cast<float>((h + 3) / 4);
		ok             = draw(glow, r.glow, {r.zero, r.index, r.surface, r.normal, r.palette, r.fx, r.zero}, 0.0f)
			 && draw(bloom, r.bloom[0], {r.zero, r.glow}, 0.0f, 2u, hw, 0.0f)
			 && draw(bloom, r.bloom[1], {r.zero, r.bloom[0]}, 0.0f, 2u, 0.0f, hh)
			 && draw(bloom, r.bloom[2], {r.zero, r.bloom[1]}, 0.0f, 2u, 2 * hw, 0.0f)
			 && draw(bloom, r.bloom[3], {r.zero, r.bloom[2]}, 0.0f, 2u, 0.0f, qh);
		halo_near = r.bloom[1];
		halo_far  = r.bloom[3];
	}
	// Lighting: 0 placeholder, 1 index, 2 surface, 3 normals, 4 palette, 5-8 occlusion 0-3, 9 fx, 10 mask,
	// 11 glass, 12 ceiling, 13 roof, 14 prints, 15 ao.
	ok = ok
		 && draw(lighting, r.lit,
				 {r.zero, r.index, r.surface, r.normal, r.palette, b[0], b[1], b[2], b[3], r.fx, r.zero, r.glass, r.zero, roof,
				  r.zero_r8, ao_out},
				 0.0f)
		 // Post: 0 lit, 1-2 bloom (half and quarter size, filtered), 3 surface, 4 lut, 5 roof.
		 && draw(post, r.final_tex, {r.lit, halo_near, halo_far, r.surface, r.lut, roof}, 0.0f, 2u | 4u | 16u);
	if (!ok) {
		r.drawn = false;
		SDL_CancelGPUCommandBuffer(cb);
		fail(std::string("render pass: ") + SDL_GetError());
		return false;
	}
	if (!SDL_SubmitGPUCommandBuffer(cb)) {
		r.drawn = false;
		fail(std::string("submit: ") + SDL_GetError());
		return false;
	}
	r.drawn = true;
	return true;
}
#endif
