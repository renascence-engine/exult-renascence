/*
 * hidden-probe.c: can SDL3's GPU renderer run on the RTX 5080 with no visible window?
 * Usage: hidden-probe <hidden|shown> [frames]
 *   The video driver comes from SDL_VIDEODRIVER (windows or offscreen) and the GPU API from SDL_GPU_DRIVER.
 *   Result on the RTX 5080 (14 Dec): windows + hidden + vulkan works over SSH; offscreen + vulkan and any D3D12 do not.
 * Prints: video driver, GPU driver, GPU device name, whether a swap chain/renderer was made, pixels read back,
 * and every top-level window the process owns with its IsWindowVisible state (Windows only).
 * Build (MSYS2 CLANG64): clang -O1 hidden-probe.c -o hidden-probe.exe -lSDL3 -luser32
 */
#include <SDL3/SDL.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#ifdef _WIN32
#	include <windows.h>

static BOOL CALLBACK Enum_cb(HWND h, LPARAM unused) {
	(void)unused;
	DWORD pid = 0;
	GetWindowThreadProcessId(h, &pid);
	if (pid == GetCurrentProcessId()) {
		char cls[128] = "", title[128] = "";
		GetClassNameA(h, cls, sizeof cls);
		GetWindowTextA(h, title, sizeof title);
		printf("TOPLEVEL hwnd=%p class=%s title='%s' visible=%d iconic=%d\n", (void*)h, cls, title, IsWindowVisible(h) ? 1 : 0,
			   IsIconic(h) ? 1 : 0);
	}
	return TRUE;
}

static void List_windows(void) {
	printf("--- top-level windows of this process ---\n");
	EnumWindows(Enum_cb, 0);
}
#else
static void List_windows(void) {}
#endif

int main(int argc, char** argv) {
	int hidden = argc > 1 && !strcmp(argv[1], "hidden");
	int frames = argc > 2 ? atoi(argv[2]) : 30;
	if (!SDL_Init(SDL_INIT_VIDEO)) {
		printf("FAIL SDL_Init: %s\n", SDL_GetError());
		return 2;
	}
	printf("video_driver=%s\n", SDL_GetCurrentVideoDriver());
	SDL_WindowFlags fl  = SDL_WINDOW_HIGH_PIXEL_DENSITY | (hidden ? SDL_WINDOW_HIDDEN : 0);
	SDL_Window*     win = SDL_CreateWindow("probe", 960, 600, fl);
	if (!win) {
		printf("FAIL SDL_CreateWindow: %s\n", SDL_GetError());
		return 3;
	}
	SDL_Renderer* r = SDL_CreateRenderer(win, "gpu");
	if (!r) {
		printf("FAIL gpu renderer: %s\n", SDL_GetError());
		List_windows();
		return 4;
	}
	printf("renderer=%s\n", SDL_GetRendererName(r));
	SDL_PropertiesID rp  = SDL_GetRendererProperties(r);
	SDL_GPUDevice*   dev = SDL_GetPointerProperty(rp, SDL_PROP_RENDERER_GPU_DEVICE_POINTER, NULL);
	if (dev) {
		printf("gpu_driver=%s\n", SDL_GetGPUDeviceDriver(dev));
		SDL_PropertiesID dp = SDL_GetGPUDeviceProperties(dev);
		printf("gpu_name=%s\n", SDL_GetStringProperty(dp, SDL_PROP_GPU_DEVICE_NAME_STRING, "?"));
		printf("gpu_driver_info=%s %s\n", SDL_GetStringProperty(dp, SDL_PROP_GPU_DEVICE_DRIVER_NAME_STRING, "?"),
			   SDL_GetStringProperty(dp, SDL_PROP_GPU_DEVICE_DRIVER_VERSION_STRING, "?"));
	} else {
		printf("gpu_device=none\n");
	}
	SDL_SetRenderVSync(r, 0);
	int    bad = 0;
	Uint64 t0  = SDL_GetTicks();
	for (int i = 0; i < frames; i++) {
		SDL_SetRenderDrawColor(r, 10, 200, 30, 255);
		SDL_RenderClear(r);
		SDL_FRect rc = {100, 100, 200, 100};
		SDL_SetRenderDrawColor(r, 250, 20, 20, 255);
		SDL_RenderFillRect(r, &rc);
		if (i == frames - 1) {
			SDL_Surface* s = SDL_RenderReadPixels(r, NULL);
			if (s) {
				Uint8 px_r, px_g, px_b, px_a;
				SDL_ReadSurfacePixel(s, 150, 150, &px_r, &px_g, &px_b, &px_a);
				printf("readback(150,150)=%d,%d,%d,%d (want 250,20,20)\n", px_r, px_g, px_b, px_a);
				bad = !(px_r > 240 && px_g < 40);
				SDL_DestroySurface(s);
			} else {
				printf("FAIL readback: %s\n", SDL_GetError());
				bad = 1;
			}
		}
		if (!SDL_RenderPresent(r)) {
			printf("FAIL present: %s\n", SDL_GetError());
			bad = 1;
			break;
		}
	}
	printf("frames=%d ms=%llu\n", frames, (unsigned long long)(SDL_GetTicks() - t0));
	SDL_WindowFlags nf = SDL_GetWindowFlags(win);
	printf("sdl_window_flags hidden=%d minimized=%d\n", (nf & SDL_WINDOW_HIDDEN) ? 1 : 0, (nf & SDL_WINDOW_MINIMIZED) ? 1 : 0);
	List_windows();
	printf("RESULT %s\n", bad ? "BAD" : "OK");
	SDL_DestroyRenderer(r);
	SDL_DestroyWindow(win);
	SDL_Quit();
	return bad;
}
