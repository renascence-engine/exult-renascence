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
#include "Speech.h"

#ifdef _WIN32

#	ifndef NOMINMAX
#		define NOMINMAX
#	endif
#	include <windows.h>
#	include <objbase.h>
#	include <sapi.h>

#	include <algorithm>
#	include <atomic>
#	include <cmath>
#	include <condition_variable>
#	include <thread>

/*
 *  Windows: SAPI 5 (ISpVoice). The line is rendered into a memory stream as
 *  22 kHz 16-bit mono PCM and handed back, so Exult's mixer plays it. All
 *  COM work is on the backend's own thread (MTA); speak() and stop() only
 *  queue. SAPI lists the desktop and OneCore voices registered for SAPI;
 *  the newer "natural" voices of Windows 11 are not among them.
 *
 *  Not built or run on the machine that wrote it: CI compiles it, a tester
 *  on Windows proves it (see docs/tts.md).
 */
namespace {
	// The SAPI class and interface ids, written out so no import library
	// (sapi.lib, or MinGW's uuid set) is needed.
	const GUID kWaveFormatEx = {
			0xC31ADBAE, 0x527F, 0x4ff5, {0xA2, 0x30, 0xF6, 0x2B, 0xB6, 0x1F, 0xF7, 0x0C}
    };
	const CLSID kSpVoice = {
			0x96749377, 0x3391, 0x11D2, {0x9E, 0xE3, 0x00, 0xC0, 0x4F, 0x79, 0x73, 0x96}
    };
	const IID kISpVoice = {
			0x6C44DF74, 0x72B9, 0x4992, {0xA1, 0xEC, 0xEF, 0x99, 0x6E, 0x04, 0x22, 0xD4}
    };
	const CLSID kSpStream = {
			0x715D9C59, 0x4442, 0x11D2, {0x96, 0x05, 0x00, 0xC0, 0x4F, 0x8E, 0xE6, 0x28}
    };
	const IID kISpStream = {
			0x12E3CCA9, 0x7518, 0x44C5, {0xA5, 0xE7, 0xBA, 0x5A, 0x79, 0xCB, 0x92, 0x9E}
    };
	const CLSID kSpCategory = {
			0xA910187F, 0x0C7A, 0x45AC, {0x92, 0xCC, 0x59, 0xED, 0xAF, 0xB7, 0x7B, 0x53}
    };
	const IID kISpCategory = {
			0x2D3D3845, 0x39AF, 0x4850, {0xBB, 0xF9, 0x40, 0xB4, 0x97, 0x80, 0x01, 0x1D}
    };
	const CLSID kSpObjectToken = {
			0xEF411752, 0x3736, 0x4CB4, {0x9C, 0x8C, 0x8E, 0xF4, 0xCC, 0xB5, 0x8E, 0xFE}
    };
	const IID kISpObjectToken = {
			0x14056589, 0xE16C, 0x11D2, {0xBB, 0x90, 0x00, 0xC0, 0x4F, 0x8E, 0xE6, 0xC0}
    };
	0xC31ADBAE, 0x527F, 0x4ff5, {0xA2, 0x30, 0xF6, 0x2B, 0xB6, 0x1F, 0xF7, 0x0C}
};

std::wstring widen(const std::string& utf8) {
	if (utf8.empty()) {
		return std::wstring();
	}
	const int    n = MultiByteToWideChar(CP_UTF8, 0, utf8.data(), int(utf8.size()), nullptr, 0);
	std::wstring w(size_t(std::max(n, 0)), L'\0');
	if (n > 0) {
		MultiByteToWideChar(CP_UTF8, 0, utf8.data(), int(utf8.size()), w.data(), n);
	}
	return w;
}

std::string narrow(const wchar_t* w) {
	if (!w || !*w) {
		return std::string();
	}
	const int   n = WideCharToMultiByte(CP_UTF8, 0, w, -1, nullptr, 0, nullptr, nullptr);
	std::string s(size_t(std::max(n, 1)) - 1, '\0');
	if (n > 1) {
		WideCharToMultiByte(CP_UTF8, 0, w, -1, s.data(), n, nullptr, nullptr);
	}
	return s;
}

class Sapi_backend : public Speech_backend {
public:
	Sapi_backend()
			: worker([this] {
				  run();
			  }) {
		std::unique_lock<std::mutex> lock(m);
		cv.wait(lock, [this] {
			return started;
		});
	}

	~Sapi_backend() override {
		{
			const std::lock_guard<std::mutex> lock(m);
			quit = true;
		}
		stop();
		cv.notify_all();
		worker.join();
	}

	const char* name() const override {
		return "sapi";
	}

	bool available() const override {
		return ok;
	}

	bool renders_to_buffer() const override {
		return true;
	}

	std::vector<Speech_voice> voices() const override {
		const std::lock_guard<std::mutex> lock(m);
		return voice_list;
	}

	void speak(const std::string& utf8, const Speech_request& req) override {
		{
			const std::lock_guard<std::mutex> lock(m);
			text    = utf8;
			request = req;
			pending = true;
			working = true;
			cancel++;
		}
		purge();
		cv.notify_all();
	}

	void stop() override {
		{
			const std::lock_guard<std::mutex> lock(m);
			pending = false;
			cancel++;
		}
		purge();
	}

	bool busy() const override {
		const std::lock_guard<std::mutex> lock(m);
		return working;
	}

private:
	// Ends a Speak() in progress on the worker thread (ISpVoice is free threaded).
	void purge() {
		ISpVoice* v = live_voice.load();
		if (v) {
			v->Speak(nullptr, SPF_PURGEBEFORESPEAK, nullptr);
		}
	}

	void list_voices() {
		ISpObjectTokenCategory* cat = nullptr;
		if (FAILED(CoCreateInstance(kSpCategory, nullptr, CLSCTX_ALL, kISpCategory, reinterpret_cast<void**>(&cat)))) {
			return;
		}
		if (SUCCEEDED(cat->SetId(L"HKEY_LOCAL_MACHINE\\SOFTWARE\\Microsoft\\Speech\\Voices", FALSE))) {
			IEnumSpObjectTokens* en = nullptr;
			if (SUCCEEDED(cat->EnumTokens(nullptr, nullptr, &en)) && en) {
				ISpObjectToken* tok = nullptr;
				while (en->Next(1, &tok, nullptr) == S_OK) {
					LPWSTR id = nullptr;
					LPWSTR nm = nullptr;
					if (SUCCEEDED(tok->GetId(&id))) {
						Speech_voice sv;
						sv.id = narrow(id);
						if (SUCCEEDED(tok->GetStringValue(nullptr, &nm)) && nm) {
							sv.name = narrow(nm);
							CoTaskMemFree(nm);
						} else {
							sv.name = sv.id;
						}
						voice_list.push_back(std::move(sv));
						CoTaskMemFree(id);
					}
					tok->Release();
				}
				en->Release();
			}
		}
		cat->Release();
	}

	void select_voice(ISpVoice* v, const std::string& id) {
		if (id.empty()) {
			return;
		}
		ISpObjectToken* tok = nullptr;
		if (SUCCEEDED(CoCreateInstance(kSpObjectToken, nullptr, CLSCTX_ALL, kISpObjectToken, reinterpret_cast<void**>(&tok)))) {
			const std::wstring wid = widen(id);
			if (SUCCEEDED(tok->SetId(nullptr, wid.c_str(), FALSE))) {
				v->SetVoice(tok);
			}
			tok->Release();
		}
	}

	// Speak into a memory stream; returns the PCM.
	bool render(ISpVoice* v, const std::wstring& wtext, Speech_pcm& pcm) {
		IStream* mem = nullptr;
		if (FAILED(CreateStreamOnHGlobal(nullptr, TRUE, &mem))) {
			return false;
		}
		ISpStream* sp   = nullptr;
		bool       good = false;
		if (SUCCEEDED(CoCreateInstance(kSpStream, nullptr, CLSCTX_ALL, kISpStream, reinterpret_cast<void**>(&sp)))) {
			WAVEFORMATEX wf{};
			wf.wFormatTag      = WAVE_FORMAT_PCM;
			wf.nChannels       = 1;
			wf.nSamplesPerSec  = 22050;
			wf.wBitsPerSample  = 16;
			wf.nBlockAlign     = 2;
			wf.nAvgBytesPerSec = 44100;
			if (SUCCEEDED(sp->SetBaseStream(mem, kWaveFormatEx, &wf)) && SUCCEEDED(v->SetOutput(sp, TRUE))) {
				if (SUCCEEDED(v->Speak(wtext.c_str(), SPF_ASYNC | SPF_IS_NOT_XML | SPF_PURGEBEFORESPEAK, nullptr))) {
					v->WaitUntilDone(INFINITE);
					sp->Close();    // Flushes into the base stream.
					STATSTG st{};
					if (SUCCEEDED(mem->Stat(&st, STATFLAG_NONAME)) && st.cbSize.QuadPart > 0) {
						const size_t         bytes = size_t(st.cbSize.QuadPart);
						std::vector<uint8_t> raw(bytes);
						LARGE_INTEGER        zero{};
						ULONG                got = 0;
						mem->Seek(zero, STREAM_SEEK_SET, nullptr);
						if (SUCCEEDED(mem->Read(raw.data(), ULONG(bytes), &got)) && got >= 2) {
							pcm.rate     = 22050;
							pcm.channels = 1;
							pcm.samples.resize(got / 2);
							for (size_t k = 0; k < pcm.samples.size(); k++) {
								pcm.samples[k] = int16_t(uint16_t(raw[2 * k]) | uint16_t(raw[2 * k + 1] << 8));
							}
							good = true;
						}
					}
				}
			}
			v->SetOutput(nullptr, FALSE);
			sp->Release();
		}
		mem->Release();
		return good;
	}

	void run() {
		const bool com = SUCCEEDED(CoInitializeEx(nullptr, COINIT_MULTITHREADED));
		ISpVoice*  v   = nullptr;
		ok             = SUCCEEDED(CoCreateInstance(kSpVoice, nullptr, CLSCTX_ALL, kISpVoice, reinterpret_cast<void**>(&v)));
		if (ok) {
			list_voices();
			live_voice = v;
		}
		{
			const std::lock_guard<std::mutex> lock(m);
			started = true;
		}
		cv.notify_all();
		std::unique_lock<std::mutex> lock(m);
		while (!quit) {
			cv.wait(lock, [this] {
				return quit || pending;
			});
			if (quit) {
				break;
			}
			const std::string    line = text;
			const Speech_request req  = request;
			const unsigned       mark = cancel;
			pending                   = false;
			lock.unlock();
			Speech_pcm pcm;
			bool       good = false;
			if (v) {
				select_voice(v, req.voice_id);
				v->SetRate(long(std::lround(
						std::clamp(req.rate < 1.0f ? (req.rate - 1.0f) * 20.0f : (req.rate - 1.0f) * 10.0f, -10.0f, 10.0f))));
				good = render(v, widen(line), pcm);
			}
			lock.lock();
			const bool wanted = mark == cancel && !pending;
			lock.unlock();
			if (wanted) {
				deliver(req.generation, pcm, good);
			}
			lock.lock();
			if (!pending) {
				working = false;
			}
		}
		lock.unlock();
		live_voice = nullptr;
		if (v) {
			v->Release();
		}
		if (com) {
			CoUninitialize();
		}
	}

	mutable std::mutex        m;
	std::condition_variable   cv;
	std::string               text;
	Speech_request            request;
	std::vector<Speech_voice> voice_list;
	std::atomic<ISpVoice*>    live_voice{nullptr};
	bool                      pending = false;
	bool                      working = false;
	bool                      quit    = false;
	bool                      started = false;
	bool                      ok      = false;
	unsigned                  cancel  = 0;
	std::thread               worker;
};
}    // namespace

std::unique_ptr<Speech_backend> Make_system_speech_backend() {
	auto b = std::make_unique<Sapi_backend>();
	return b->available() ? std::unique_ptr<Speech_backend>(std::move(b)) : nullptr;
}

#endif    // _WIN32
