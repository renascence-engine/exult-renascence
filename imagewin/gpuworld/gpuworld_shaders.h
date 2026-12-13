/*
 *  gpuworld_shaders.h - The Relit shaders in every format the SDL GPU device may take.
 *  Shaders::select(device) picks one format, like imagewin/scaler_shaders.h; the
 *  vertex shader is that header's full-screen triangle.
 *
 *  Copyright (C) 2026  The Exult Team
 *  GPL-2.0-or-later.  The fragment shaders are Britannia Relit's (see shaders/README.md).
 */
#ifndef GPUWORLD_SHADERS_H
#define GPUWORLD_SHADERS_H
#include <SDL3/SDL.h>
#if SDL_VERSION_ATLEAST(3, 4, 0)
#	include <type_traits>
#	include "../scaler_shaders.h"
#	include "gpuworld_dxil.h"
#	include "gpuworld_metal.h"
#	include "gpuworld_spirv.h"

namespace Gpu_world_shaders {
	using Code = ScaleFX::Shaders::Code;

	enum Program : Uint8 {
		occlusion,
		blur,
		lighting,
		post,
		ao,
		glow,
		bloom,
		program_count
	};

	// Sampler counts of each fragment shader (the bindings the GLSL declares).
	constexpr Uint32 sampler_counts[program_count] = {5, 4, 16, 6, 5, 7, 2};
	constexpr Uint32 uniform_buffers               = 4;

	struct Set {
		SDL_GPUShaderFormat format = SDL_GPU_SHADERFORMAT_INVALID;
		Code                vertex;
		Code                fragment[program_count];

		explicit operator bool() const {
			return format != SDL_GPU_SHADERFORMAT_INVALID;
		}
	};

	template <class T, size_t N>
	Code view(const T (&data)[N], SDL_GPUShaderFormat format, const char* entry) {
		return {reinterpret_cast<const Uint8*>(data), sizeof(data) - (std::is_same_v<T, char> ? 1 : 0), format, entry};
	}

	// The first of SPIR-V, DXIL (when the header holds it), Metal that the device takes; an empty Set if none.
	inline Set select_formats(SDL_GPUShaderFormat supported) {
		Set s;
		if (supported & SDL_GPU_SHADERFORMAT_SPIRV) {
			s.format              = SDL_GPU_SHADERFORMAT_SPIRV;
			s.fragment[occlusion] = view(SPIRV::occlusion, s.format, "main");
			s.fragment[blur]      = view(SPIRV::blur, s.format, "main");
			s.fragment[lighting]  = view(SPIRV::lighting, s.format, "main");
			s.fragment[post]      = view(SPIRV::post, s.format, "main");
			s.fragment[ao]       = view(SPIRV::ao, s.format, "main");
			s.fragment[glow]       = view(SPIRV::glow, s.format, "main");
			s.fragment[bloom]       = view(SPIRV::bloom, s.format, "main");
		} else if ((supported & SDL_GPU_SHADERFORMAT_DXIL) && DXIL::present) {
			s.format              = SDL_GPU_SHADERFORMAT_DXIL;
			s.fragment[occlusion] = view(DXIL::occlusion, s.format, "main");
			s.fragment[blur]      = view(DXIL::blur, s.format, "main");
			s.fragment[lighting]  = view(DXIL::lighting, s.format, "main");
			s.fragment[post]      = view(DXIL::post, s.format, "main");
			if (DXIL::look_shaders) {
				s.fragment[ao] = view(DXIL::ao, s.format, "main");
			}
			if (DXIL::look_shaders) {
				s.fragment[glow] = view(DXIL::glow, s.format, "main");
			}
			if (DXIL::look_shaders) {
				s.fragment[bloom] = view(DXIL::bloom, s.format, "main");
			}
		} else if (supported & SDL_GPU_SHADERFORMAT_MSL) {
			s.format              = SDL_GPU_SHADERFORMAT_MSL;
			s.fragment[occlusion] = view(METAL::occlusion, s.format, "main0");
			s.fragment[blur]      = view(METAL::blur, s.format, "main0");
			s.fragment[lighting]  = view(METAL::lighting, s.format, "main0");
			s.fragment[post]      = view(METAL::post, s.format, "main0");
			s.fragment[ao]       = view(METAL::ao, s.format, "main0");
			s.fragment[glow]       = view(METAL::glow, s.format, "main0");
			s.fragment[bloom]       = view(METAL::bloom, s.format, "main0");
		}
		if (s) {
			s.vertex = ScaleFX::Shaders::code_for_formats(s.format, ScaleFX::Shaders::passvertex);
			if (!s.vertex.bytes) {
				s = Set();
			}
		}
		return s;
	}

	inline Set select(SDL_GPUDevice* device) {
		return device ? select_formats(SDL_GetGPUShaderFormats(device)) : Set();
	}
}    // namespace Gpu_world_shaders
#endif
#endif
