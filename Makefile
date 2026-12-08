CXX ?= g++
CXXFLAGS ?= -O2 -pipe
LOCAL_BUILD ?= 0
ifeq ($(LOCAL_BUILD),1)
CXXFLAGS += -DKALWER_LOCAL_BUILD
endif
CXXFLAGS += -pthread -std=c++20 -Wall -Wextra -Wpedantic
PKGS = libcurl gstreamer-1.0 gstreamer-app-1.0 gstreamer-video-1.0 wayland-client gtk+-3.0 json-glib-1.0 pangocairo epoxy vte-2.91
ifneq ($(shell pkg-config --exists x11 xtst && echo yes),)
PKGS += x11 xtst
CXXFLAGS += -DKALWER_HAVE_XTEST
endif
# Optional: native Wayland popup placement. X11/XWayland needs no extra library.
ifneq ($(shell pkg-config --exists gtk-layer-shell-0 && echo yes),)
PKGS += gtk-layer-shell-0
CXXFLAGS += -DKALWER_HAVE_LAYER_SHELL
endif
PREFIX ?= $(HOME)/.local
BINDIR ?= $(PREFIX)/bin

.PHONY: all clean install

all: elephant-field

elephant-field: dither_press.hpp delaypress_input.hpp notification_gtk.hpp service_popup_gtk.hpp media_preview_gtk.hpp service_client.hpp file_surface.hpp file_browser_gtk.hpp categories.hpp categories_gtk.hpp notes_commands.hpp notes_client.hpp notes_gtk.hpp native_results.hpp unicode_search.hpp ssh_hosts.hpp emoticons.hpp vendor/unicode/names.inc vendor/unicode/preview.inc main.cpp fred_gtk.hpp fred/api.h multiline_gtk.hpp popup_placement.hpp build-koom/bundle.o appearance.hpp signal_geometry.hpp live_backdrop.hpp backdrop_linux.hpp protocols/toplevel-protocol.o peggle.hpp garden.hpp chess.hpp shop.hpp tetris.hpp breakout.hpp kar.hpp kar_art.hpp game_assets.hpp kar_pixels.hpp kar_physics.hpp kar_course.hpp game_trials.hpp koom.hpp calculator_format.hpp passive_koins.hpp games.hpp games_gtk.hpp gpu_game.hpp gpu_dither.hpp elevation_linux.hpp system_file_index.hpp launcher_commands.hpp update_status.hpp release_selection.hpp
	$(CXX) $(CXXFLAGS) $(shell pkg-config --cflags $(PKGS)) main.cpp protocols/toplevel-protocol.o build-koom/bundle.o -Wl,-z,noexecstack -o $@ $(shell pkg-config --libs $(PKGS)) -lm -ldl

install: elephant-field
	install -Dm755 elephant-field $(DESTDIR)$(BINDIR)/elephant-field
	ln -sfn elephant-field $(DESTDIR)$(BINDIR)/kalwer
	install -Dm644 assets/kalwer.svg $(DESTDIR)$(PREFIX)/share/icons/hicolor/scalable/apps/kalwer.svg
	install -Dm644 kalwer.desktop $(DESTDIR)$(PREFIX)/share/applications/kalwer.desktop

clean:
	rm -f elephant-field

protocols/toplevel-protocol.o: protocols/toplevel-protocol.c
	$(CC) -c $< -o $@

build-koom/kalwer-koom: koom/host.c koom/audio.c koom/build.py $(wildcard vendor/doomgeneric/*.[ch]) $(wildcard vendor/miniaudio/*.h) $(wildcard vendor/TinySoundFont/*.h)
	python3 koom/build.py

build-koom/bundle.o: build-koom/kalwer-koom Makefile
	ld -r -b binary build-koom/kalwer-koom -o $@
	objcopy --rename-section .data=.rodata,alloc,load,readonly,data,contents $@
