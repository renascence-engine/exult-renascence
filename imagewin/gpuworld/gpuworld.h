/*
 *  gpuworld.h - The Relit tier's GPU side: Britannia Relit's lighting passes
 *  (occlusion, blur, lighting, post) on the SDL GPU device of the renderer,
 *  fed by the shaded-light recorder.  Off unless config/video/relit/enabled is
 *  yes and the window has the GPU renderer; the CPU Shaded path stays the fallback.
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
 *  The pass sequence, the sampler and uniform bindings and the texture formats
 *  follow Britannia Relit's imagewin/lightrender.cc (Copyright (C) 2026
 *  Britannia Relit, GPL-2.0-or-later, https://github.com/britannia-relit/britannia-relit,
 *  commit f2fdb21680d1b3383d1d5e1d78c749745df64479).  Changed from there: the
 *  passes are driven directly on SDL_GPU beside the SDL renderer, the pipelines
 *  are made on a worker thread, and the inputs come from our recorder.
 */
#ifndef GPUWORLD_H
#define GPUWORLD_H
#include "gpuworld_core.h"
#include "lut_core.h"

#include <SDL3/SDL.h>

#include <atomic>
#include <memory>
#include <string>
#include <vector>

// What one frame needs.  The index, surface and normal planes are width x height,
// tight; rows row0 to row1 changed since the last render (all rows at the first one).
struct Gpu_world_input {
	int                                width = 0, height = 0;
	const uint8_t*                     index   = nullptr;    // The unlit frame, palette indexes.
	const uint8_t*                     surface = nullptr;    // RGBA8, Gpu_world_core::Make_row.
	const uint8_t*                     normals = nullptr;    // RGBA8.
	int                                row0 = 0, row1 = 0;
	const uint8_t*                     palette = nullptr;    // 768 bytes of RGB 0-255, or null if unchanged.
	Gpu_world_core::Frame_params       frame;
	std::vector<Gpu_world_core::Light> lights;
	// The look's colour table (Lut_look) and its strength in per cent, or null for none.  Uploaded as a 3D
	// texture when its serial or size changes, so a changed look costs one upload and no recorder work.
	const Lut_core::Table* lut          = nullptr;
	int                    lut_strength = 0;
	// The roof map (Gpu_world_core::Make_roof_map: 2 * roof_map_size bytes), or null for an open sky.  Uploaded when
	// its serial changes; the frame's has_roof_map and roof_tx, roof_ty say where it lies.
	const uint8_t* roof_map    = nullptr;
	uint64_t       roof_serial = 0;
};
#if SDL_VERSION_ATLEAST(3, 4, 0)
class Gpu_world {
public:
	enum class State : uint8_t {
		building,
		ready,
		failed
	};

	using Input = Gpu_world_input;

	explicit Gpu_world(SDL_Renderer* renderer);
	~Gpu_world();
	Gpu_world(const Gpu_world&)            = delete;
	Gpu_world& operator=(const Gpu_world&) = delete;
	// Takes the renderer's device and starts building the pipelines on a worker
	// thread.  False (and failed()) if the device takes no shader format we ship.
	bool create();

	State state() const {
		return state_.load(std::memory_order_acquire);
	}

	bool ready() const {
		return state() == State::ready;
	}

	bool failed() const {
		return state() == State::failed;
	}

	// Milliseconds the pipelines took (valid once ready or failed), and why it failed.
	int compile_ms() const {
		return compile_ms_;
	}

	const std::string& error() const {
		return error_;
	}

	const char* driver() const;
	// Joins the worker once it has finished (ready or failed).  Main thread, each paint: the process may exit
	// without destroying the world, and a finished thread that is never joined is a leaked thread.
	void reap();
	// Runs the passes.  False (and failed()) if the device refused something; the caller draws the CPU image.
	bool render(const Input& in);

	// The lit world, RGBA, width x height; null before the first render.
	SDL_Texture* output() const {
		return result_;
	}

	void destroy();

private:
	struct Resources;
	bool                         resize(int w, int h);
	bool                         upload_lut(SDL_GPUCopyPass* cp, const Lut_core::Table& lut);
	bool                         upload_roof(SDL_GPUCopyPass* cp, const uint8_t* roof_map);
	void                         release_resources();
	void                         build_pipelines();    // The worker thread.
	void                         fail(const std::string& why);
	SDL_Renderer*                renderer_ = nullptr;
	SDL_GPUDevice*               device_   = nullptr;
	SDL_Thread*                  worker_   = nullptr;
	std::atomic<State>           state_{State::building};
	std::atomic<bool>            cancel_{false};
	int                          compile_ms_ = 0;
	int                          cached_     = 0;
	std::string                  error_;
	SDL_Texture*                 result_ = nullptr;
	std::unique_ptr<Resources>   res_;
	int                          width_ = 0, height_ = 0;
	bool                         tight_rows_ = false;
	Gpu_world_core::Frame_blocks blocks_;
	static int SDLCALL           worker_main(void* self);
};
#else
// SDL before 3.4 has no GPU world: a stub that is never ready, so callers fall back to the CPU path.
class Gpu_world {
public:
	using Input = Gpu_world_input;

	explicit Gpu_world(SDL_Renderer*) {}

	bool create() {
		return false;
	}

	bool ready() const {
		return false;
	}

	bool failed() const {
		return true;
	}

	const std::string& error() const {
		static const std::string msg = "needs SDL 3.4";
		return msg;
	}

	const char* driver() const {
		return "none";
	}

	bool render(const Input&) {
		return false;
	}

	SDL_Texture* output() const {
		return nullptr;
	}
};
#endif
#endif
