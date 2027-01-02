ACLOCAL_AMFLAGS = -I m4

AM_CPPFLAGS = -I$(srcdir) -I$(srcdir)/headers -I$(srcdir)/imagewin -I$(srcdir)/shapes \
	-I$(srcdir)/server -I$(srcdir)/data -I$(srcdir)/gamemgr \
	-I$(srcdir)/objs -I$(srcdir)/conf -I$(srcdir)/files -I$(srcdir)/gumps \
	-I$(srcdir)/audio -I$(srcdir)/audio/midi_drivers -I$(srcdir)/pathfinder -I$(srcdir)/quests -I$(srcdir)/controller \
	-I$(srcdir)/usecode -I$(srcdir)/shapes/shapeinf \
	$(SDL_CFLAGS) $(OGG_CFLAGS) $(PNG_CFLAGS) $(INCDIRS) $(WINDOWING_SYSTEM) \
	$(DEBUG_LEVEL) $(OPT_LEVEL) $(WARNINGS) $(CPPFLAGS) -DEXULT_DATADIR=\"$(EXULT_DATADIR)\"

SUBDIRS = files conf data shapes imagewin pathfinder \
	gamemgr flic usecode tools audio quests controller gumps objs server \
	mapedit desktop docs

if BUILD_MODS
SUBDIRS += content
endif

# Build top-level android dir when building the apk with a native build.
if ANDROID_APK
SUBDIRS += android
endif

# Build android lib dir when cross-compiling for android.
if ANDROID
SUBDIRS += android/lib
AM_CPPFLAGS += -I$(srcdir)/android/lib/include
ANDROID_LIB = android/lib/src/libandroid.la
endif

EXULTSOURCES =	\
	actions.cc	\
	actions.h	\
	actor_save_limits.h	\
	actorio.cc	\
	actors.cc	\
	actors.h	\
	args.cc		\
	args.h		\
	browser.cc	\
	browser.h	\
	cheat.cc	\
	cheat.h		\
	cheat_screen.cc	\
	cheat_screen_actors.cc \
	cheat_weather.cc \
	cheat_weather.h \
	weatherdrops.cc \
	weatherdrops.h \
	gamedoctor.cc \
	gamedoctor.h \
	gamedoctor_checkup.cc \
	cheat_screen.h	\
	cheat_screen_strings.h	\
	combat.cc	\
	combat.h	\
	combat_opts.h	\
	headers/common_types.h	\
	dir.cc		\
	dir.h		\
	drag.cc		\
	drag.h		\
	effects.cc	\
	effects.h	\
	headers/exceptions.h	\
	exult.cc	\
	exult.h		\
	exulticon.h	\
	exultmenu.cc	\
	exultmenu.h	\
	exult_constants.h	\
	fnames.h	\
	frameseq.h	\
	game.cc		\
	game.h		\
	gameclk.cc	\
	gameclk.h	\
	gamedat.cc	\
	gamemap.cc	\
	gamemap.h	\
	gamerend.cc	\
	gamerend.h	\
	health_bars_core.cc	\
	health_bars_core.h	\
	gamewin.cc	\
	gamewin.h	\
	headers/gamma.h	\
	hash_utils.h	\
	headers/ignore_unused_variable_warning.h	\
	headers/ios_state.hpp	\
	istring.cc	\
	istring.h	\
	keys.cc		\
	keys.h		\
	keyactions.cc	\
	keyactions.h	\
	map_edit_undo.cc	\
	map_edit_undo.h	\
	map_undo.cc	\
	map_undo.h	\
	menulist.cc	\
	menulist.h	\
	monsters.cc	\
	monsters.h	\
	mouse.cc	\
	mouse.h		\
	npcnear.cc	\
	npcnear.h	\
	npctime.cc	\
	npctime.h	\
	palette.cc	\
	palette.h	\
	palette_rules.cc	\
	palette_rules.h	\
	sun_tint.cc	\
	sun_tint.h	\
	lut_core.cc	\
	lut_core.h	\
	lut_look.cc	\
	lut_look.h	\
	moons_core.cc	\
	moons_core.h	\
	seasons.cc	\
	seasons.h	\
	seasons_core.cc	\
	seasons_core.h	\
	relit_data.cc	\
	relit_stamp.cc	\
	relit_stamp.h	\
	treelayer.cc	\
	treelayer.h	\
	relit_terrain.h	\
	relit_data.h	\
	relit_data_game.cc	\
	relit_frame.cc	\
	relit_climate.cc	\
	relit_devscript.cc	\
	relit_climate.h	\
	relit_climate_core.h	\
	relit_collect.cc	\
	relit_collect.h	\
	relit_collect_core.cc	\
	relit_shim.h	\
	relit_solids.h	\
	party.cc	\
	party.h		\
	party_formation_core.cc	\
	party_formation_core.h	\
	perf.cc		\
	perf.h		\
	paths.cc	\
	paths.h		\
	headers/pent_include.h	\
	playscene.cc	\
	playscene.h	\
	codexlog.cc	\
	codexlog.h	\
	questlog.cc	\
	questlog.h	\
	readnpcs.cc	\
	rect.h		\
	scene_layer.h	\
	schedule.cc	\
	schedule.h	\
	shadedlight.cc	\
	shadedlight.h	\
	shadedgrid.cc	\
	shadedgrid.h	\
	shadedgrid_data.h	\
	shadedweather.cc	\
	shadedweather.h	\
	shapeid.cc	\
	shapeid.h	\
	singles.h	\
	sleep_time.cc	\
	sleep_time.h	\
	sleep_time_core.cc	\
	sleep_time_core.h	\
	headers/span.h	\
	touchui.cc	\
	touchui.h	\
	text_effect_ticks.h	\
	tiles.h		\
	tqueue.cc	\
	tqueue.h	\
	txtscroll.cc	\
	txtscroll.h	\
	ui_frame_timing.cc	\
	ui_frame_timing.h	\
	verify.cc	\
	verify.h	\
	version.cc	\
	version.h	\
	smoothzoom.cc	\
	smoothzoom.h	\
	smoothzoom_core.cc	\
	smoothzoom_core.h	\
	environment.cc	\
	environment.h	\
	environment_core.cc	\
	environment_core.h	\
	npcextra.cc	\
	npcextra.h	\
	npcextra_core.cc	\
	npcextra_core.h	\
	worldmap.cc	\
	worldmap.h	\
	worldmap_hires.cc	\
	worldmap_hires.h

# gumps comes first: it uses audio (Tts), quests and shapes (pngio), and a GNU ld pass over static libraries only
# resolves symbols from libraries that come after the user.
EXULTLIBS = \
	gumps/libgumps.la \
	pathfinder/libpathfinder.la		\
	audio/libaudio.la	\
	controller/libcontroller.la	\
	audio/midi_drivers/libmididrv.la	\
	audio/midi_drivers/timidity/libtimidity.la	\
	quests/libquests.la	\
	conf/libconf.la		\
	imagewin/libimagewin.la	\
	server/libserver.la \
	gamemgr/libgamemgr.la	\
	flic/libflic.la \
	usecode/libusecode.la	\
	shapes/libshapes.la \
	shapes/shapeinf/libshapeinf.la \
	objs/libobjs.la \
	files/libu7file.la \
	files/sha1/libsha1.la \
	files/zip/libminizip.la \
	$(ANDROID_LIB)

EXULTLIBADD = \
	$(EXULTLIBS) $(PNG_LIBS) \
	$(SDL_LIBS) $(SYSLIBS) $(x_libraries) $(ICON_FILE) \
	$(ZLIB_LIBS) $(OGG_LIBS) $(MT32EMU_LIBS) $(FLUID_LIBS) $(ALSA_LIBS)

EXULTDEPENDENCIES = $(ICON_FILE) $(EXULTLIBS)

# If we've been asked to build exult as a library...
if BUILD_LIBEXULT
lib_LTLIBRARIES = libexult.la
libexult_la_SOURCES = $(EXULTSOURCES)
libexult_la_LIBADD = $(EXULTLIBADD)
libexult_la_DEPENDENCIES = $(EXULTDEPENDENCIES)
libexult_la_LDFLAGS=-release $(PACKAGE_VERSION)

# Otherwise we must be building an executable
else # !BUILD_LIBEXULT
if BUILD_EXULT
bin_PROGRAMS = exult
exult_SOURCES = $(EXULTSOURCES)
exult_LDADD = $(EXULTLIBADD)
exult_DEPENDENCIES = $(EXULTDEPENDENCIES)

# Workaround for automake issue with using the same sources for both a library and an executable.
# See https://www.gnu.org/software/automake/manual/html_node/Objects-created-both-with-libtool-and-without.html
exult_CPPFLAGS = $(AM_CPPFLAGS)
else # !BUILD_EXULT
bin_PROGRAMS =
endif
endif

# Unit tests (make check). serial-tests avoids needing automake's test-driver.
AUTOMAKE_OPTIONS = serial-tests
# The larger rain and snow pass and the palette rules parser are pure logic; the tests build their sources directly.
check_PROGRAMS = weatherdrops_test palette_rules_test sun_tint_test lut_test moons_test seasons_test smoothzoom_test npcextra_test environment_test shaded_speed_test npc_slot_test hires_overlay_test relit_data_test relit_stamp_test relit_collect_test relit_climate_test relit_hdrows_test
TESTS = weatherdrops_test palette_rules_test sun_tint_test lut_test moons_test seasons_test smoothzoom_test npcextra_test environment_test shaded_speed_test npc_slot_test hires_overlay_test relit_data_test relit_stamp_test relit_collect_test relit_climate_test relit_hdrows_test
relit_data_test_SOURCES = relit_data.cc relit_data.h relit_data_test.cc
relit_data_test_CPPFLAGS = $(AM_CPPFLAGS)
relit_climate_test_SOURCES = relit_climate_test.cc relit_climate_core.h relit_climate.h relit_data.cc relit_data.h
relit_climate_test_CPPFLAGS = $(AM_CPPFLAGS)
relit_stamp_test_SOURCES = relit_stamp_test.cc imagewin/relit/gbuffer.h
relit_stamp_test_CPPFLAGS = $(AM_CPPFLAGS)
relit_collect_test_SOURCES = relit_collect_test.cc relit_collect_core.cc relit_collect.h
relit_collect_test_CPPFLAGS = $(AM_CPPFLAGS)
relit_hdrows_test_SOURCES = relit_hdrows_test.cc imagewin/relit/hdlights.h imagewin/relit/gbuffer.h
relit_hdrows_test_CPPFLAGS = $(AM_CPPFLAGS)
# The relief rows (hd_lights.txt), the relief depth passes and the roof slopes (Britannia Relit v0.3.2).
check_PROGRAMS += relit_relief_test relit_relief_depth_test relit_rooflighting_test
TESTS += relit_relief_test relit_relief_depth_test relit_rooflighting_test
relit_relief_test_SOURCES = relit_relief_test.cc imagewin/relit/relief/table.h imagewin/relit/relief/profiles.h
relit_relief_test_CPPFLAGS = $(AM_CPPFLAGS)
relit_relief_depth_test_SOURCES = relit_relief_depth_test.cc
relit_relief_depth_test_CPPFLAGS = $(AM_CPPFLAGS)
relit_rooflighting_test_SOURCES = relit_rooflighting_test.cc imagewin/relit/rooflighting.cc imagewin/relit/rooflighting.h
relit_rooflighting_test_CPPFLAGS = $(AM_CPPFLAGS)
weatherdrops_test_SOURCES = weatherdrops_test.cc weatherdrops.cc weatherdrops.h
weatherdrops_test_CPPFLAGS = $(AM_CPPFLAGS)
palette_rules_test_SOURCES = palette_rules.cc palette_rules.h palette_rules_test.cc
palette_rules_test_CPPFLAGS = $(AM_CPPFLAGS)
sun_tint_test_SOURCES = sun_tint.cc sun_tint.h sun_tint_test.cc
sun_tint_test_CPPFLAGS = $(AM_CPPFLAGS)
lut_test_SOURCES = lut_core.cc lut_core.h lut_test.cc
lut_test_CPPFLAGS = $(AM_CPPFLAGS)
moons_test_SOURCES = moons_core.cc moons_core.h moons_test.cc
moons_test_CPPFLAGS = $(AM_CPPFLAGS)
seasons_test_SOURCES = seasons_core.cc seasons_core.h seasons_test.cc
seasons_test_CPPFLAGS = $(AM_CPPFLAGS)
smoothzoom_test_SOURCES = smoothzoom_core.cc smoothzoom_core.h smoothzoom_test.cc
smoothzoom_test_CPPFLAGS = $(AM_CPPFLAGS)
npcextra_test_SOURCES = npcextra_core.cc npcextra_core.h npcextra_test.cc
npcextra_test_CPPFLAGS = $(AM_CPPFLAGS)
environment_test_SOURCES = environment_core.cc environment_core.h environment_test.cc
environment_test_CPPFLAGS = $(AM_CPPFLAGS)
shaded_speed_test_SOURCES = shaded_speed_test.cc shadedweather.h shadedlight.h
shaded_speed_test_CPPFLAGS = $(AM_CPPFLAGS)
npc_slot_test_SOURCES = npc_slot.h npc_slot_test.cc
npc_slot_test_CPPFLAGS = $(AM_CPPFLAGS)
hires_overlay_test_SOURCES = gumps/Hires_assets.cc gumps/Hires_assets.h gumps/Hires_bars.cc gumps/Hires_bars.h gumps/Hires_face_pass.cc gumps/Hires_face_pass.h gumps/Hires_overlay_test.cc
hires_overlay_test_CPPFLAGS = $(AM_CPPFLAGS)
# Regression test: outlining a flat (non-RLE) frame must not abort. Built and run by "make check".
check_PROGRAMS += test_outline_flat_frame
TESTS += test_outline_flat_frame
test_outline_flat_frame_SOURCES = tests/test_outline_flat_frame.cc
test_outline_flat_frame_CPPFLAGS = $(AM_CPPFLAGS)
test_outline_flat_frame_LDADD = $(EXULTLIBADD)

# Regression test: moving a terrain object when map-editing must not change a template other chunks share.
check_PROGRAMS += test_terrain_drag_template
TESTS += test_terrain_drag_template
check_PROGRAMS += test_map_undo
TESTS += test_map_undo
test_terrain_drag_template_SOURCES = tests/test_terrain_drag_template.cc
test_terrain_drag_template_CPPFLAGS = $(AM_CPPFLAGS)
# Map-editing undo stack (map_undo.cc): steps, grouping, depth, redo.
test_map_undo_SOURCES = tests/test_map_undo.cc map_undo.cc
test_map_undo_CPPFLAGS = $(AM_CPPFLAGS)
# Headless scenario for --autotest-npc and --autotest-event; skips (77) without Serpent Isle and SIR_ROOT.
TESTS += tools/test/autotest_options.sh

EXTRA_DIST = 	\
	tools/test/autotest_options.sh \
	tools/test/autotest_probe.uc \
	README \
	FAQ \
	README.md \
	README.windows \
	README.macOS \
	Makefile.common \
	Makefile.mingw \
	Info.plist.in \
	stamp-h.in \
	third_party/README.md \
	third_party/stb_truetype.h \
	win32/exult.ico \
	win32/exultico.rc \
	win32/exultstudio.ico \
	win32/exultstudioico.rc \
	win32/exconfig.cc \
	win32/exconfig.def \
	win32/exconfig.h \
	win32/exconfig.rc \
	win32/exult.exe.manifest \
	win32/exult_installer.iss \
	win32/exult_shpplugin_installer.iss \
	win32/exult_studio.exe.manifest \
	win32/exult_studio_installer.iss \
	win32/exult_tools_installer.iss \
	win32/glib-xp.patch \
	win32/README-SDL.txt \
	macosx/exult.icns \
	macosx/exult_studio_info.plist.in \
	macosx/diskback.png \
	macosx/DS_Store \
	macosx/exult_studio.bundle \
	macosx/exult_studio_entitlements.plist \
	macosx/exult_studio.icns \
	macosx/exult_studio_launcher.sh \
	msvcstuff/vs2019/.gitignore \
	msvcstuff/vs2019/Exult.sln \
	msvcstuff/vs2019/Exult.vcxproj \
	msvcstuff/vs2019/Exult.vcxproj.filters \
	msvcstuff/vs2019/dirent.h \
	msvcstuff/vs2019/expack/expack.vcxproj \
	msvcstuff/vs2019/expack/expack.vcxproj.filters \
	msvcstuff/vs2019/msvc_include.h \
	msvcstuff/vs2019/packages.config \
	msvcstuff/vs2019/unistd.h \
	ios/Exult.xcodeproj \
	ios/Exult.xcodeproj/project.pbxproj \
	ios/GamePadView.h \
	ios/GamePadView.m \
	ios/Images/Icon.png \
	ios/Images/btn.png \
	ios/Images/btnpressed.png \
	ios/Images/dpadglass-east.png \
	ios/Images/dpadglass-north.png \
	ios/Images/dpadglass-northeast.png \
	ios/Images/dpadglass-northwest.png \
	ios/Images/dpadglass-south.png \
	ios/Images/dpadglass-southeast.png \
	ios/Images/dpadglass-southwest.png \
	ios/Images/dpadglass-west.png \
	ios/Images/dpadglass.png \
	ios/Images/joypad-glass-east.png \
	ios/Images/joypad-glass-north.png \
	ios/Images/joypad-glass-northeast.png \
	ios/Images/joypad-glass-northwest.png \
	ios/Images/joypad-glass-south.png \
	ios/Images/joypad-glass-southeast.png \
	ios/Images/joypad-glass-southwest.png \
	ios/Images/joypad-glass-west.png \
	ios/Images/joypad-glass.png \
	ios/Images/joythumb-glass.png \
	ios/Info.plist \
	ios/Media.xcassets/Contents.json \
	ios/Media.xcassets/AppIcon.appiconset/Contents.json \
	ios/Media.xcassets/AppIcon.appiconset/Icon-App-20x20@1x.png \
	ios/Media.xcassets/AppIcon.appiconset/Icon-App-20x20@2x.png \
	ios/Media.xcassets/AppIcon.appiconset/Icon-App-20x20@3x.png \
	ios/Media.xcassets/AppIcon.appiconset/Icon-App-29x29@1x.png \
	ios/Media.xcassets/AppIcon.appiconset/Icon-App-29x29@2x.png \
	ios/Media.xcassets/AppIcon.appiconset/Icon-App-29x29@3x.png \
	ios/Media.xcassets/AppIcon.appiconset/Icon-App-40x40@1x.png \
	ios/Media.xcassets/AppIcon.appiconset/Icon-App-40x40@2x.png \
	ios/Media.xcassets/AppIcon.appiconset/Icon-App-40x40@3x.png \
	ios/Media.xcassets/AppIcon.appiconset/Icon-App-57x57@1x.png \
	ios/Media.xcassets/AppIcon.appiconset/Icon-App-57x57@2x.png \
	ios/Media.xcassets/AppIcon.appiconset/Icon-App-60x60@2x.png \
	ios/Media.xcassets/AppIcon.appiconset/Icon-App-60x60@3x.png \
	ios/Media.xcassets/AppIcon.appiconset/Icon-App-72x72@1x.png \
	ios/Media.xcassets/AppIcon.appiconset/Icon-App-72x72@2x.png \
	ios/Media.xcassets/AppIcon.appiconset/Icon-App-76x76@1x.png \
	ios/Media.xcassets/AppIcon.appiconset/Icon-App-76x76@2x.png \
	ios/Media.xcassets/AppIcon.appiconset/Icon-App-83.5x83.5@2x.png \
	ios/Media.xcassets/AppIcon.appiconset/Icon-AppStore.png \
	ios/Media.xcassets/AppIcon.appiconset/Icon-Small-50x50@1x.png \
	ios/Media.xcassets/AppIcon.appiconset/Icon-Small-50x50@2x.png \
	ios/SDL2/dummy \
	ios/data/dummy \
	ios/include/config.h \
	ios/include/ios_utils.h \
	ios/ios_utils.mm \
	ios/libmt32emu/dummy \
	ios/libmt32emu.xcodeproj/project.pbxproj \
	ios/libogg/dummy \
	ios/libogg.xcodeproj/project.pbxproj \
	ios/libvorbis/dummy \
	ios/libvorbis.xcodeproj/project.pbxproj \
	tools/mockup/LICENCE \
	tools/mockup/Makefile \
	tools/mockup/README \
	tools/mockup/defs.h \
	tools/mockup/main.h \
	tools/mockup/map.png \
	tools/mockup/mappings.txt \
	tools/mockup/mappings_alternative.txt \
	tools/mockup/main.c \
	tools/smooth/AUTHORS \
	tools/smooth/COPYING \
	tools/smooth/ChangeLog \
	tools/smooth/INSTALL \
	tools/smooth/README \
	tools/smooth/config.h \
	tools/smooth/globals.h \
	tools/smooth/image.h \
	tools/smooth/linked.h \
	tools/smooth/param.h \
	tools/smooth/plugin.h \
	tools/smooth/plugins/README \
	tools/smooth/plugins/README.Stream \
	tools/smooth/plugins/plugin_randomize.c \
	tools/smooth/plugins/plugin_smooth.c \
	tools/smooth/plugins/plugin_stream.c \
	tools/smooth/rough.bmp \
	tools/smooth/smooth.c \
	tools/smooth/smooth.h \
	tools/smooth/smooth.sln \
	tools/smooth/smooth.vcproj \
	tools/smooth/smoothed.bmp \
	tools/smooth/config.c \
	tools/smooth/image.c \
	tools/smooth/linked.c \
	tools/smooth/param.c \
	tools/smooth/plugin.c \
	server/servewin32.cc \
	server/servewin32.h

win32/exultico.o: $(srcdir)/win32/exultico.rc $(srcdir)/win32/exult.ico
	$(WINDRES) $(srcdir)/win32/exultico.rc win32/exultico.o

#explicitly add gitinfo.h as dependency of version.o
exult-version.$(OBJEXT) version.$(OBJEXT): gitinfo.h

#gitinfo.h will be generated if certain git files change
gitinfo.h: $(srcdir)/.git/index $(srcdir)/.git/HEAD $(srcdir)/.git/config Makefile
	@cd $(srcdir); \
	if git rev-parse HEAD >/dev/null 2>&1;then  \
		echo //this file is generated by the exult build process > gitinfo-new.h; \
		echo "#define GIT_REVISION \"`git rev-parse HEAD`\"" >> gitinfo-new.h; \
		echo "static constexpr const char * GIT_TAG[] = {" >> gitinfo-new.h; \
		git tag -l --points-at HEAD --format="\"%(refname:short)\"," >> gitinfo-new.h; \
		echo "\"\"};">> gitinfo-new.h; \
		git branch --list "`git branch --show-current`" --format="%(if)%(upstream)%(then)#define GIT_REMOTE_BRANCH \"%(upstream:strip=-1)\"%(end)" >> gitinfo-new.h; \
		echo >> gitinfo-new.h; \
		echo "#define GIT_REMOTE_URL \"`git ls-remote --get-url`\"" >> gitinfo-new.h; \
		echo >> gitinfo-new.h; \
		echo Built gitinfo.h; \
		if test -f gitinfo.h && diff -q gitinfo-new.h gitinfo.h >/dev/null; then \
			rm gitinfo-new.h; \
		else \
			mv gitinfo-new.h gitinfo.h; \
		fi; \
	fi


#these do nothing but are here just incase the files dosn't exist so prerequities are met
$(srcdir)/.git/index:
$(srcdir)/.git/HEAD:
$(srcdir)/.git/config:

# Unit test for the floating text duration maths (header only).
check_PROGRAMS += text_effect_ticks_test
TESTS += text_effect_ticks_test
text_effect_ticks_test_SOURCES = text_effect_ticks.h text_effect_ticks_test.cc
text_effect_ticks_test_CPPFLAGS = $(AM_CPPFLAGS)
BUILT_SOURCES=gitinfo.h
# Unit tests (make check). serial-tests avoids needing automake's test-driver.
AUTOMAKE_OPTIONS = serial-tests
check_PROGRAMS += conversation_text_test
TESTS += conversation_text_test
conversation_text_test_SOURCES = conversation_text_test.cc
conversation_text_test_CPPFLAGS = $(AM_CPPFLAGS)

CLEANFILES = gitinfo.h *~

# Enemy health bar geometry (no game state, no SDL).
check_PROGRAMS += health_bars_test
TESTS += health_bars_test
health_bars_test_SOURCES = health_bars_core.cc health_bars_core.h health_bars_test.cc
health_bars_test_CPPFLAGS = $(AM_CPPFLAGS)



# Party formation geometry and the sideways turn (no game state, no SDL).
check_PROGRAMS += party_formation_test
TESTS += party_formation_test
party_formation_test_SOURCES = party_formation_core.cc party_formation_core.h \
	party_formation_test.cc dir.cc dir.h
party_formation_test_CPPFLAGS = $(AM_CPPFLAGS)


# Sleep with time passing: the time-lapse maths (no game state, no SDL).
check_PROGRAMS += sleep_time_test
TESTS += sleep_time_test
sleep_time_test_SOURCES = sleep_time_core.cc sleep_time_core.h sleep_time_test.cc
sleep_time_test_CPPFLAGS = $(AM_CPPFLAGS)

# Unit tests (make check). serial-tests avoids needing automake's test-driver.
AUTOMAKE_OPTIONS = serial-tests
# Pure text helpers (UTF-8 and line breaking): no SDL, no game state; the tests build their sources directly.
check_PROGRAMS += text_utf8_test text_linebreak_test font_map_runes_test
TESTS += text_utf8_test text_linebreak_test font_map_runes_test
text_utf8_test_SOURCES = text_utf8_test.cc shapes/text_utf8.cc shapes/text_utf8.h
text_utf8_test_CPPFLAGS = $(AM_CPPFLAGS) -DTEXT_SRCDIR=\"$(abs_srcdir)\"
text_linebreak_test_SOURCES = text_linebreak_test.cc shapes/text_linebreak.cc shapes/text_linebreak.h \
	shapes/text_linebreak_data.inc shapes/text_utf8.cc shapes/text_utf8.h
text_linebreak_test_CPPFLAGS = $(AM_CPPFLAGS) -DTEXT_SRCDIR=\"$(abs_srcdir)\"
font_map_runes_test_SOURCES = font_map_runes_test.cc shapes/font_map_runes.cc shapes/font_map_runes.h
font_map_runes_test_CPPFLAGS = $(AM_CPPFLAGS) -DTEXT_SRCDIR=\"$(abs_srcdir)\"
EXTRA_DIST += tests/text/linebreak_cases.txt tools/sir/gen_linebreak.py
if MACOSX
include $(srcdir)/macosx/macosx.am
else
install-exec-local:

clean-local:

endif
# The oracle of the relief rows and their generator (relit_relief_test reads the oracle).
EXTRA_DIST += tools/sir/relit-sync/relief-dump-v032.txt tools/sir/relit-sync/gen_relief_rows.py
# Classic-blit skip logic while the lit picture is up (header only).
check_PROGRAMS += classic_stale_test
TESTS += classic_stale_test
classic_stale_test_SOURCES = classic_stale_test.cc imagewin/classic_stale.h
classic_stale_test_CPPFLAGS = $(AM_CPPFLAGS)
