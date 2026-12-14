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

#ifdef __APPLE__

#	import <AVFoundation/AVFoundation.h>
#	import <CoreFoundation/CoreFoundation.h>
#	import <Foundation/Foundation.h>

#	include <algorithm>
#	include <atomic>

/*
 *  macOS (and iOS, same API): AVSpeechSynthesizer. The line is rendered with
 *  -writeUtterance:toBufferCallback: into PCM that is handed back, so
 *  Exult's mixer plays it (volume, pause). Findings from the spike
 *  (see the feature card):
 *   - the callbacks need the main run loop to turn, so pump() (called by the
 *     game on the main thread) runs it for a moment;
 *   - the buffers come faster than real time, so the whole line is
 *     collected and handed back at the zero-length buffer that ends it;
 *   - stopSpeakingAtBoundary does not cancel callbacks already queued, so
 *     every callback checks the generation it belongs to.
 *  Without a render (play_direct) the line is spoken on the system output.
 *
 *  Compiled with -fobjc-arc.
 */
namespace {
	class Avspeech_backend : public Speech_backend {
	public:
		Avspeech_backend() {
			queue = dispatch_queue_create("exult.tts", DISPATCH_QUEUE_SERIAL);
		}

		~Avspeech_backend() override {
			active.store(0);    // Not stop(): no virtual call while destroying.
			working.store(false);
			// Let the queue drain before the synthesizer goes.
			dispatch_sync(queue, ^{
			  synth = nil;
			});
			// Let the framework finish the main-thread work it queued for the
			// synthesizer (it owns small allocations until then).
			if ([NSThread isMainThread]) {
				CFRunLoopRunInMode(kCFRunLoopDefaultMode, 0.05, false);
			}
		}

		const char* name() const override {
			return "avspeech";
		}

		bool available() const override {
			return true;
		}

		bool renders_to_buffer() const override {
			return true;
		}

		// -initWithSSMLRepresentation: (pauses, phonemes), macOS 13 and iOS 16.
		bool supports_ssml() const override {
			if (@available(macOS 13.0, iOS 16.0, *)) {
				return true;
			}
			return false;
		}

		std::vector<Speech_voice> voices() const override {
			std::vector<Speech_voice> out;
			@autoreleasepool {
				for (AVSpeechSynthesisVoice* v in [AVSpeechSynthesisVoice speechVoices]) {
					Speech_voice sv;
					sv.id       = v.identifier ? [v.identifier UTF8String] : "";
					sv.name     = v.name ? [v.name UTF8String] : sv.id;
					sv.language = v.language ? [v.language UTF8String] : "";
					// AVSpeechSynthesisVoiceQuality: 1 default (compact), 2 enhanced, 3 premium (macOS 13).
					const long q = long(v.quality);
					sv.quality   = q >= 3 ? 2 : q == 2 ? 1 : 0;
					// Novelty voices (Bells, Zarvox ...): AVSpeechSynthesisVoiceTraitIsNoveltyVoice (macOS 14).
					if (@available(macOS 14.0, iOS 17.0, *)) {
						sv.novelty = (v.voiceTraits & AVSpeechSynthesisVoiceTraitIsNoveltyVoice) != 0;
					}
					// Male or female, where the system says (macOS 14); else Speech_voice_gender guesses from the name.
					if (@available(macOS 14.0, iOS 17.0, *)) {
						sv.gender = v.gender == AVSpeechSynthesisVoiceGenderMale     ? 0
									: v.gender == AVSpeechSynthesisVoiceGenderFemale ? 1
																					 : -1;
					}
					out.push_back(std::move(sv));
				}
			}
			return out;
		}

		void speak(const std::string& utf8, const Speech_request& req) override {
			active.store(req.generation);
			working.store(true);
			NSString* text = [[NSString alloc] initWithBytes:utf8.data() length:utf8.size() encoding:NSUTF8StringEncoding];
			if (!text) {    // Not valid UTF-8 after all.
				finish(req.generation, Speech_pcm(), false);
				return;
			}
			const std::string voice      = req.voice_id;
			const uint64_t    generation = req.generation;
			const float       rate       = req.rate;
			const float       pitch      = req.pitch;
			const float       volume     = req.volume;
			const bool        direct     = req.play_direct;
			NSString*         ssml       = req.ssml.empty() ? nil
															: [[NSString alloc] initWithBytes:req.ssml.data()
                                                                         length:req.ssml.size()
                                                                       encoding:NSUTF8StringEncoding];
			dispatch_async(queue, ^{
			  if (active.load() != generation) {    // Stopped before it started.
				  return;
			  }
			  AVSpeechSynthesizer* engine = synth;
			  if (!engine) {
				  engine = [[AVSpeechSynthesizer alloc] init];
				  synth  = engine;
			  }
			  [engine stopSpeakingAtBoundary:AVSpeechBoundaryImmediate];
			  AVSpeechUtterance* utt = nil;
			  if (ssml) {    // Nil when the system does not accept the markup: then the plain text is spoken.
				  if (@available(macOS 13.0, iOS 16.0, *)) {
					  utt = [[AVSpeechUtterance alloc] initWithSSMLRepresentation:ssml];
				  }
			  }
			  if (!utt) {
				  utt = [AVSpeechUtterance speechUtteranceWithString:text];
			  }
			  NSString* voice_id = voice.empty() ? nil : [NSString stringWithUTF8String:voice.c_str()];
			  if (voice_id) {
				  AVSpeechSynthesisVoice* v = [AVSpeechSynthesisVoice voiceWithIdentifier:voice_id];
				  if (v) {
					  utt.voice = v;
				  }
			  }
			  utt.rate = std::clamp(
					  AVSpeechUtteranceDefaultSpeechRate * rate, AVSpeechUtteranceMinimumSpeechRate,
					  AVSpeechUtteranceMaximumSpeechRate);
			  utt.pitchMultiplier = std::clamp(pitch, 0.5f, 2.0f);
			  utt.volume          = std::clamp(volume, 0.0f, 1.0f);
			  if (direct) {
				  [engine speakUtterance:utt];
				  finish(generation, Speech_pcm(), true);
				  return;
			  }
			  auto pcm   = std::make_shared<Speech_pcm>();
			  auto ended = std::make_shared<bool>(false);    // The terminator can arrive more than once.
			  [engine writeUtterance:utt
					  toBufferCallback:^(AVAudioBuffer* buffer) {
						if (active.load() != generation) {    // Stale: drop.
							return;
						}
						if (![buffer isKindOfClass:[AVAudioPCMBuffer class]]) {
							return;
						}
						AVAudioPCMBuffer* b = static_cast<AVAudioPCMBuffer*>(buffer);
						if (b.frameLength == 0) {    // The end of the line.
							if (!*ended) {
								*ended = true;
								finish(generation, *pcm, true);
							}
							return;
						}
						if (*ended) {
							return;
						}
						append(*pcm, b);
					  }];
			});
		}

		void stop() override {
			active.store(0);
			working.store(false);
			if (!queue) {
				return;
			}
			dispatch_async(queue, ^{
			  if (synth) {
				  [synth stopSpeakingAtBoundary:AVSpeechBoundaryImmediate];
			  }
			});
		}

		bool busy() const override {
			return working.load();
		}

		void set_paused(bool paused) override {
			dispatch_async(queue, ^{
			  if (!synth) {
				  return;
			  }
			  if (paused) {
				  [synth pauseSpeakingAtBoundary:AVSpeechBoundaryImmediate];
			  } else {
				  [synth continueSpeaking];
			  }
			});
		}

		void pump() override {
			// Let the main run loop deliver the synthesizer's callbacks.
			for (int i = 0; i < 4; i++) {
				if (CFRunLoopRunInMode(kCFRunLoopDefaultMode, 0, true) != kCFRunLoopRunHandledSource) {
					break;
				}
			}
		}

	private:
		static void append(Speech_pcm& pcm, AVAudioPCMBuffer* b) {
			const size_t frames = b.frameLength;
			const int    chans  = int(b.format.channelCount);
			if (frames == 0 || chans < 1 || chans > 2) {
				return;
			}
			if (pcm.samples.empty()) {
				pcm.rate     = int(b.format.sampleRate);
				pcm.channels = chans;
			} else if (pcm.channels != chans) {
				return;
			}
			const size_t at = pcm.samples.size();
			pcm.samples.resize(at + frames * size_t(chans));
			if (b.floatChannelData) {
				for (int c = 0; c < chans; c++) {
					const float* src = b.floatChannelData[c];
					for (size_t k = 0; k < frames; k++) {
						const float v                                   = std::clamp(src[k], -1.0f, 1.0f);
						pcm.samples[at + k * size_t(chans) + size_t(c)] = int16_t(v * 32767.0f);
					}
				}
			} else if (b.int16ChannelData) {
				for (int c = 0; c < chans; c++) {
					const int16_t* src = b.int16ChannelData[c];
					for (size_t k = 0; k < frames; k++) {
						pcm.samples[at + k * size_t(chans) + size_t(c)] = src[k];
					}
				}
			} else {
				pcm.samples.resize(at);
			}
		}

		void finish(uint64_t generation, const Speech_pcm& pcm, bool ok) {
			if (active.load() != generation) {
				return;
			}
			working.store(false);
			deliver(generation, pcm, ok);
		}

		dispatch_queue_t      queue = nullptr;
		AVSpeechSynthesizer*  synth = nil;    // Only touched on the queue.
		std::atomic<uint64_t> active{0};
		std::atomic<bool>     working{false};
	};
}    // namespace

std::unique_ptr<Speech_backend> Make_system_speech_backend() {
	return std::make_unique<Avspeech_backend>();
}

#endif    // __APPLE__
