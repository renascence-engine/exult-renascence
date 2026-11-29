AM_CPPFLAGS = -I$(top_srcdir)/headers -I$(top_srcdir) -I$(top_srcdir)/files \
		-I$(top_srcdir)/imagewin -I$(top_srcdir)/shapes -I$(top_srcdir)/objs \
		-I$(top_srcdir)/audio -I$(top_srcdir)/audio/midi_drivers \
		-I$(top_srcdir)/conf -I$(top_srcdir)/usecode -I$(top_srcdir)/data \
		-I$(top_srcdir)/shapes/shapeinf -I$(top_srcdir)/gumps -I$(top_srcdir)/pathfinder \
		-I$(top_srcdir)/controller \
		$(SDL_CFLAGS) $(OGG_CFLAGS) $(INCDIRS) \
		$(WINDOWING_SYSTEM) $(DEBUG_LEVEL) $(OPT_LEVEL) $(WARNINGS) $(CPPFLAGS)
if BUILD_EXULT
noinst_LTLIBRARIES = libcontroller.la
libcontroller_la_SOURCES =	\
	Controller.cc	\
	Controller.h	\
	Controller_map.cc	\
	Controller_map.h	\
	Pad_logic.cc	\
	Pad_logic.h
# Pure logic with no SDL and no game types; the test builds the sources directly.
check_PROGRAMS = controller_map_test
TESTS = controller_map_test
controller_map_test_SOURCES = Controller_map_test.cc Controller_map.cc Controller_map.h Pad_logic.cc Pad_logic.h
controller_map_test_CPPFLAGS = $(AM_CPPFLAGS)
EXTRA_DIST = 		\
	module.mk
endif
CLEANFILES = *~
