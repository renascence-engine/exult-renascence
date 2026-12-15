AM_CPPFLAGS = -I$(top_srcdir)/headers -I$(top_srcdir) -I$(top_srcdir)/imagewin -I$(top_srcdir)/shapes \
		-I$(top_srcdir)/objs -I$(top_srcdir)/files  -I$(top_srcdir)/ -I$(top_srcdir)/gumps \
		-I$(top_srcdir)/conf -I$(top_srcdir)/audio/midi_drivers \
		$(SDL_CFLAGS) $(OGG_CFLAGS) \
		$(INCDIRS) $(WINDOWING_SYSTEM) $(DEBUG_LEVEL) $(OPT_LEVEL) $(WARNINGS) $(CPPFLAGS)

if BUILD_EXULT
SUBDIRS = midi_drivers

noinst_LTLIBRARIES = libaudio.la

libaudio_la_SOURCES =	\
	Audio.cc	\
	Audio.h		\
	Midi.cc		\
	Midi.h		\
	conv.cc		\
	conv.h		\
	soundtest.cc	\
	soundtest.h	\
	convmusic.h     \
	AudioChannel.cc \
	AudioChannel.h  \
	AudioMixer.cc   \
	AudioMixer.h    \
	AudioSample.cc  \
	AudioSample.h   \
	OggAudioSample.cc \
	OggAudioSample.h  \
	RawAudioSample.cc \
	RawAudioSample.h  \
	VocAudioSample.cc \
	VocAudioSample.h  \
	WavAudioSample.cc \
	WavAudioSample.h  \
	Speech.cc         \
	Speech.h          \
	Tts.cc            \
	Tts.h             \
	Voice_pack.cc     \
	Voice_pack.h      \
	Voice_player.cc   \
	Voice_player.h    \
	speech_cmd.cc     \
	speech_fake.cc    \
	speech_speechd.cc \
	speech_win.cc
if MACOSX
# The macOS voice (AVSpeechSynthesizer); the same file serves iOS.
libaudio_la_SOURCES += speech_mac.mm
# The C++ flags (optimisation, sanitisers) apply to the Objective-C++ file too.
libaudio_la_OBJCXXFLAGS = -std=gnu++17 -stdlib=libc++ -fobjc-arc $(AM_OBJCXXFLAGS) $(CXXFLAGS)
endif
# Unit tests of the speech engine layer (text clean-up, queue, fake backend).
check_PROGRAMS = speech_test voice_pack_test
speech_test_SOURCES = Speech_test.cc Speech.cc Speech.h speech_cmd.cc speech_fake.cc speech_speechd.cc
speech_test_CXXFLAGS = $(AM_CXXFLAGS) $(CXXFLAGS)
# Unit tests of the voice clip pack layer (hash, index, lookup, gain and pan).
voice_pack_test_SOURCES = Voice_pack_test.cc Voice_pack.cc Voice_pack.h
voice_pack_test_CXXFLAGS = $(AM_CXXFLAGS) $(CXXFLAGS)
TESTS = speech_test voice_pack_test

EXTRA_DIST = 		\
	module.mk	\
	mtest		\
	README
endif

CLEANFILES = *~
