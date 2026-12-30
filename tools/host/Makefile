# The firmware (figOS, the hub, main) on the Mac, or on Windows in MSYS2's clang64 (bin/hom32 runs it there): see
# README.md.
#   make            build/figos-host
#   make test       goldens + the damage test (test.sh)
#   make update-goldens
#   make SIZE=240   the firmware for a 240 × 240 panel (FIG_W = FIG_H = 240) in build-240/: every screen through the 466
#                   reference transform (design/os/multi-size.md, phase 1); make test SIZE=240 runs every scenario with
#                   the damage checks, without goldens (there are none at 240 yet)
#   make BOARD=waveshare-c6-amoled-2.16   the ESP32-C6 board's: 480 × 480 square, its renderer, in build-c6/
#
# Windows (make's OS is Windows_NT there, before this file's own OS below): MSYS2 clang64, a static .exe
# (exported: a sub-make sees this file's OS, not Windows')
ifndef WIN
WIN := $(filter Windows_NT,$(OS))
endif
export WIN
EXE := $(if $(WIN),.exe,)
PYTHON ?= python3
export PYTHON
# (the tools print ≥ and ·; Windows' Python would encode them as cp1252 when its output goes to a file, and fail)
export PYTHONUTF8 = 1
FIGOS := $(abspath $(CURDIR)/../..)
OS = $(FIGOS)/components/figos
# every font the OS embeds (assets/fonts/fonts.cmake, written by tools/fonts/build-fonts.py)
FONTS = $(addprefix $(OS)/,$(shell sed -n 's/^ *"\(assets\/[^"]*\)".*/\1/p' $(OS)/assets/fonts/fonts.cmake))
EMBED = $(FONTS)
# BOARD=waveshare-c6-amoled-2.16: everything a build for that board draws with (its size, its renderer, its square glass)
BOARD ?=
ifeq ($(BOARD),waveshare-c6-amoled-2.16)
SIZE = 480
BANDS = 1
CORNER = 64
BOARD_FLAGS = -DFIG_BOARD_WS_C6_216=1
B ?= build-c6
endif
# the panel's size (the board's: 466 the Waveshare 1.75C, 240 the CrowPanel 1.28); each size builds in its own folder
SIZE ?= 466
ifeq ($(SIZE),466)
B ?= build
SIZE_FLAGS =
else
B ?= build-$(SIZE)
SIZE_FLAGS = -DFIG_W=$(SIZE) -DFIG_H=$(SIZE)
endif
# BANDS=1: the renderer of a board with no PSRAM (core/gfx_bands.c), in a build folder of its own
BANDS ?=
ifneq ($(BANDS),)
ifeq ($(B),build-$(SIZE))
B := build-$(SIZE)-bands
endif
SIZE_FLAGS += -DGFX_BANDS=1
endif
# CORNER=64: a square glass, its corners rounded by that many reference px (fig_gfx.h FIG_GLASS_CORNER)
CORNER ?=
ifneq ($(CORNER),)
ifneq ($(filter build-$(SIZE) build-$(SIZE)-bands,$(B)),)
B := $(B)-square
endif
SIZE_FLAGS += -DFIG_GLASS_CORNER=$(CORNER)
endif
SIZE_FLAGS += $(BOARD_FLAGS)
B := $(abspath $(B))

# what's compiled: the OS's drawing, toolkit and system UI; the hub, its Zigbee stack played by src/zb_fake.c; main.
# (board, audio, net, settings and console are played by src/board_host.c)
OS_SRCS = core/gfx.c core/gfx_bands.c core/glyphs.c core/imu.c core/place.c core/shapes.c core/shapes_ref.c core/text.c core/text_fonts.c core/theme.c \
          ui/spring.c ui/curved_text.c ui/scaling_list.c ui/icons.c ui/list.c ui/widgets.c ui/glass.c ui/pill.c ui/circ.c ui/carousel.c ui/dot_dial.c ui/wheels.c ui/mode_dial.c ui/thermo.c ui/ring.c ui/slices.c ui/pad.c ui/dialog.c ui/sheet.c ui/loading.c \
          sys/nav.c sys/rotary.c sys/leds.c sys/os.c sys/home.c sys/qs.c sys/settings_app.c sys/bright.c sys/buttons.c sys/clock.c sys/datetime_ui.c sys/notify.c sys/power.c sys/tour.c sys/splash.c sys/face.c sys/tall.c ui/menu.c ui/top_bar.c ui/app_icon.c sys/settings_icon.c sys/keyboard.c sys/wifi_ui.c \
          sys/recovery.c sys/recovery_ui.c sys/store_api.c sys/fig_err.c core/part.c core/recstore.c core/store.c core/logring.c core/hwinfo.c core/cdinfo.c core/files.c core/radio.c core/things.c core/net_saved.c core/sse.c core/lang.c core/lang_es.c sys/lang_ui.c sys/colour_ui.c \
          hub/hub.c hub/hub_icon.c hub/rows.c hub/panel.c hub/control.c hub/device.c hub/pair.c hub/drivers.c hub/drivers_read.c hub/drivers_ui.c hub/history.c hub/history_ui.c hub/energy.c hub/weather.c hub/weather_ui.c hub/link.c hub/link_ui.c hub/orders.c hub/zigbee.c
HOST_SRCS = src/host.c src/host_ext.c src/rtos.c src/board_host.c src/png.c src/probe.c src/sim.c src/sys_test.c src/zb_fake.c src/net_host.c \
            src/sem.c src/colour.c src/thread_clock.c src/leds_view.c

# make test's firmware is a fixture main's (src/os_test_main.c: the hub, and a stopwatch to try what any app does with);
# otherwise main/main.c, as on the board
ifneq ($(MAIN_SRC),)
MAIN_OBJS = $(B)/main/fixture_main.o
else
MAIN_OBJS = $(B)/main/main.o
endif
TEST_MAIN ?= $(CURDIR)/src/os_test_main.c
# the window (sim): SDL2 when it's installed (brew install sdl2); without it the simulator runs headless
SDL_CFLAGS := $(shell sdl2-config --cflags 2>/dev/null)
SDL_LIBS := $(shell sdl2-config --libs 2>/dev/null)
ifneq ($(SDL_LIBS),)
SDL_CFLAGS += -DHOST_SDL=1
endif
# Windows: a console program (not -mwindows) whose main is host.c's (not SDL2main's), linked statically so it runs
# from any shell with no DLLs to find; the sockets are Winsock's; MinGW's localtime_r and gmtime_r, and a few POSIX
# names (src/win_compat.h)
ifneq ($(WIN),)
HOST_SRCS += src/win_tz.c
ifneq ($(SDL_LIBS),)
SDL_CFLAGS += -DSDL_MAIN_HANDLED
SDL_LIBS := $(filter-out -mwindows -lSDL2main,$(shell sdl2-config --static-libs 2>/dev/null))
endif
WIN_CFLAGS = -D_POSIX_THREAD_SAFE_FUNCTIONS -include $(CURDIR)/src/win_compat.h
WIN_LIBS = -lws2_32
ifneq ($(NET),real)
WIN_LIBS += -static
endif
endif

CC = clang
INC = -I$(CURDIR)/third_party/cJSON -I$(OS)/include -I$(FIGOS)/main
INC_OS = -I$(OS)/core -I$(OS)/ui -I$(OS)/sys -I$(OS)/hub -I$(OS)
CFLAGS = -std=gnu11 -O2 -g -DHOST=1 $(WIN_CFLAGS) $(SIZE_FLAGS) -I$(CURDIR)/stubs -I$(CURDIR)/src $(INC) -Wall -Wno-unused-function -Wno-unused-variable \
         -Wno-unused-but-set-variable -Wno-missing-braces -Wno-deprecated-declarations
# the firmware's wall clock is the harness's (a fixed date + the fake clock), so TimeText is the same every run
FW_FLAGS = -Dtime=host_time
# the frame loop (os.c) calls the harness's wrappers (the real gfx_begin/gfx_end plus the checks)
LOOP_FLAGS = $(FW_FLAGS) -Dgfx_begin=host_gfx_begin -Dgfx_end=host_gfx_end -Dgfx_skip=host_gfx_skip

# NET=real (the interactive simulator with the network): esp_http_client over libcurl (src/http_curl.c, stubs-net/);
# the tests and scenario runs keep NET=stub.
NET ?= stub
NET_OBJS =
NET_LIBS =
ifeq ($(NET),real)
NET_OBJS += $(B)/http_curl.o $(B)/os_http.o
NET_LIBS += -lcurl
else
NET_OBJS += $(B)/http_host.o
endif
# cJSON (MIT, third_party/cJSON: the version ESP-IDF's espressif/cjson component carries): the OS's HTTPS service
# parses with it, and apps read its trees
NET_OBJS += $(B)/cJSON.o

HDRS = $(wildcard $(OS)/*/*.h) src/win_compat.h

OBJS = $(addprefix $(B)/os/,$(notdir $(OS_SRCS:.c=.o))) $(MAIN_OBJS) \
       $(addprefix $(B)/,$(notdir $(HOST_SRCS:.c=.o))) $(B)/embed.o $(NET_OBJS)

all: $(B)/figos-host$(EXE)

# (-lm: Linux keeps expf, sinf, powf and the rest in libm; macOS's libSystem has them, and -lm there is the same library)
$(B)/figos-host$(EXE): $(OBJS)
	$(CC) -o $@ $^ -lz -lpthread -lm $(SDL_LIBS) $(NET_LIBS) $(WIN_LIBS)
ifneq ($(WIN),)
# (the name the rest of the harness uses: MSYS2's sh finds figos-host.exe for it)
$(B)/figos-host: $(B)/figos-host.exe ;
.PHONY: $(B)/figos-host
endif

$(B)/http_curl.o: src/http_curl.c stubs-net/esp_http_client.h | $(B)
	$(CC) $(CFLAGS) -Istubs-net -c $< -o $@
$(B)/os_http.o: $(OS)/core/http.c $(HDRS) stubs-net/esp_http_client.h | $(B)
	$(CC) $(CFLAGS) $(INC_OS) $(FW_FLAGS) -Istubs-net -c $< -o $@
$(B)/cJSON.o: third_party/cJSON/cJSON.c | $(B)
	$(CC) -std=gnu11 -O2 -DCJSON_NESTING_LIMIT=32 -c $< -o $@
$(B)/sim.o: src/sim.c src/host.h src/host_ext.h $(HDRS) | $(B)
	$(CC) $(CFLAGS) $(INC_OS) $(SDL_CFLAGS) -c $< -o $@

$(B)/os/os.o: $(OS)/sys/os.c $(HDRS) | $(B)/os
	$(CC) $(CFLAGS) $(INC_OS) $(LOOP_FLAGS) -c $< -o $@
# text.c's fig_text_layer is renamed, so the harness's own (src/sem.c) can note each layer's string for the semantics
# tree and call it: the OS's source stays as it is
$(B)/os/text.o: $(OS)/core/text.c $(HDRS) | $(B)/os
	$(CC) $(CFLAGS) $(INC_OS) $(FW_FLAGS) -Dfig_text_layer=fig__text_layer_impl -c $< -o $@
$(B)/os/%.o: $(OS)/core/%.c $(HDRS) | $(B)/os
	$(CC) $(CFLAGS) $(INC_OS) $(FW_FLAGS) -c $< -o $@
$(B)/os/%.o: $(OS)/ui/%.c $(HDRS) | $(B)/os
	$(CC) $(CFLAGS) $(INC_OS) $(FW_FLAGS) -c $< -o $@
$(B)/os/%.o: $(OS)/sys/%.c $(HDRS) | $(B)/os
	$(CC) $(CFLAGS) $(INC_OS) $(FW_FLAGS) -c $< -o $@
$(B)/os/%.o: $(OS)/hub/%.c $(HDRS) | $(B)/os
	$(CC) $(CFLAGS) $(INC_OS) $(FW_FLAGS) -c $< -o $@
$(B)/main/fixture_main.o: $(MAIN_SRC) $(HDRS) | $(B)/main
	$(CC) $(CFLAGS) $(INC_OS) $(FW_FLAGS) -Dapp_main=app_main -c $< -o $@
$(B)/main/%.o: $(FIGOS)/main/%.c $(HDRS) | $(B)/main
	$(CC) $(CFLAGS) $(INC_OS) $(FW_FLAGS) -Dapp_main=app_main -c $< -o $@
$(B)/%.o: src/%.c src/host.h src/host_ext.h src/host_sem.h src/host_colour.h $(HDRS) | $(B)
	$(CC) $(CFLAGS) $(INC_OS) -c $< -o $@
$(B)/embed.c: embed.sh $(EMBED) | $(B)
	./embed.sh $@ $(EMBED)
$(B)/embed.o: $(B)/embed.c
	$(CC) -O0 -c $< -o $@
$(B) $(B)/os $(B)/main:
	mkdir -p $@

SCENARIOS ?= $(CURDIR)/scenarios
GOLDEN ?= $(CURDIR)/golden
export SCENARIOS GOLDEN

TB = $(B)/os-test
$(TB)/figos-host: FORCE
	@$(MAKE) -s B=$(TB) MAIN_SRC=$(TEST_MAIN) TEST_MAIN= $(TB)/figos-host$(EXE)
FORCE:

# the OS's own statics (.data/.bss: internal RAM on the board) against a budget in host bytes (64-bit: a little more than
# the board's); 11.0 KB on 2026-10-18, when the board's lowest free internal RAM in use was 35.8 KB. Over it: a buffer belongs in
# PSRAM (tools/static-ram.py says which object grew)
# 12.2 KB on 2026-10-25 with recovery, the store and the log ring (their buffers in PSRAM, their RTC records not counted
# on the board): the budget 13 KB, the board measured after (design/os/foundation.md)
# (Windows's objects, clang's COFF, count 0.4 KB more than the Mac's for the same sources)
# 16.0 KB on 2026-12-24 with the hub: 2.1 KB of its own, less than the apps it replaces had outside this count
OS_STATIC_KB ?= 16.0
# The timing budgets (smooth, no stalls) depend on this computer's speed and load, so `make test` prints them as
# warnings. FIGOS_HOST_TIMING=strict fails on them and on the OS's motion.
FIGOS_HOST_TIMING ?= warn
export FIGOS_HOST_TIMING
ifneq ($(SIZE),466)
# (the C6 board: its own scenarios too; it has no copy of what the panel was sent, and its tour has a step more: p15)
ifeq ($(BOARD),waveshare-c6-amoled-2.16)
BOARD_TEST = MORE="$(wildcard scenarios-480/*.scn)" SKIP="p7-capture p2-tour"
endif
# (the CrowPanel's: the knob on every control; no volume and no battery in its quick settings, a tour of its own)
ifeq ($(SIZE),240)
BOARD_TEST = MORE="$(wildcard scenarios-240/*.scn)" SKIP="p2-system p2-tour" RUN="--profile ../figos/profiles/crowpanel-1.28.json"
endif
# another size: every scenario with the damage checks (no ESP_LOGE, nothing drawn outside what is sent, the panel equal
# to a full render every frame); no goldens yet (phase 7 of design/os/multi-size.md)
test: $(TB)/figos-host
	@$(PYTHON) $(FIGOS)/tools/check-lang.py
	$(BOARD_TEST) ./test.sh $(TB) --no-goldens
else
test: $(TB)/figos-host
	@$(PYTHON) $(FIGOS)/tools/gen-app-icons.py --check
	@$(PYTHON) $(FIGOS)/tools/static-ram.py host $(TB)/os --budget $(OS_STATIC_KB)
	@$(PYTHON) $(FIGOS)/tools/check-sensors.py
	@$(PYTHON) $(FIGOS)/tools/check-lang.py
	$(TB)/figos-host sys-test
	@$(MAKE) -s fuzz
	@$(PYTHON) $(FIGOS)/tools/board/test_migrate.py
	@$(PYTHON) -I $(FIGOS)/tools/board/test_tools.py
	./test.sh $(TB)
	@$(PYTHON) -I $(CURDIR)/test_sim_socket.py $(TB)/figos-host   # the control socket: one simulator per socket
endif

# the flash parsers under AddressSanitizer and UndefinedBehaviorSanitizer (src/fuzz.c): the core dump's, the store's open
FUZZ_N ?= 20000
$(B)/fuzz: src/fuzz.c $(OS)/core/cdinfo.c $(OS)/core/store.c $(OS)/core/cdinfo.h $(OS)/core/store.h $(OS)/hub/drivers_read.c $(OS)/hub/drivers.h $(OS)/hub/orders.c $(OS)/hub/orders.h $(OS)/core/sse.c $(OS)/core/sse.h $(B)/cJSON.o
	@mkdir -p $(B)
	$(CC) -std=gnu11 -O1 -g -fsanitize=address,undefined -fno-sanitize-recover=undefined -DHOST=1 $(WIN_CFLAGS) -I$(CURDIR)/stubs \
	  $(SIZE_FLAGS) -I$(CURDIR)/src -I$(CURDIR)/third_party/cJSON -I$(OS)/include -I$(OS)/core -I$(OS) src/fuzz.c $(OS)/core/cdinfo.c $(OS)/core/store.c $(OS)/hub/drivers_read.c $(OS)/hub/orders.c $(OS)/core/sse.c $(B)/cJSON.o -lm -o $@
fuzz: $(B)/fuzz
	$(B)/fuzz $(FUZZ_N)

update-goldens: $(TB)/figos-host
	./test.sh $(TB) --update

# the OS's motion in each scenario, written again as the baseline make test holds it to (os-motion.txt), after an
# intended change: look at the numbers it writes first
os-baseline: $(TB)/figos-host
	./test.sh $(TB) --os-baseline

clean:
	rm -rf $(B)

# every scenario under AddressSanitizer: memory read after it was given back, or past its end. It found what the other
# checks can't see (a list's rows made anew while something still pointed at the old ones). BOARD=… as for test
AB = $(B)-asan
ASAN_MAKE = $(MAKE) -s B=$(AB) "CC=clang -fsanitize=address -fno-omit-frame-pointer" SDL_LIBS= SDL_CFLAGS= $(if $(WIN),WIN_LIBS=-lws2_32) \
            MAIN_SRC=$(TEST_MAIN) TEST_MAIN= $(AB)/figos-host$(EXE)
asan:
	@$(ASAN_MAKE)
	$(BOARD_TEST) ./asan.sh $(AB)

.PHONY: all test fuzz asan update-goldens os-baseline clean FORCE
