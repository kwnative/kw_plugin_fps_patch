# SPDX-FileCopyrightText: 2026 N.Leiten
# SPDX-License-Identifier: LicenseRef-KW-Game-Plugin
REPO_ROOT := $(patsubst %/,%,$(dir $(abspath $(lastword $(MAKEFILE_LIST)))))
KWMOD_SDK_ROOT ?= $(abspath $(REPO_ROOT)/../kw_modloader)
include $(KWMOD_SDK_ROOT)/mk/plugin.mk
.DEFAULT_GOAL := all

# Bundle builds discover optional provider headers; explicit values still win.
# Standalone builds require only the loader SDK.
PACING_SDK_ROOT ?= $(abspath $(REPO_ROOT)/../kw_plugin_pacing)
PACING_INTEGRATION_HEADER := $(PACING_SDK_ROOT)/include/kwpacing/integration/pacing_policy.h
WITH_PACING_INTEGRATION ?= $(call kwmod_bundle_integration_default,$(PACING_INTEGRATION_HEADER),kw_plugin_pacing)
# Both rendering modes are included in standard builds.
WITH_DRAW_ONLY_EXPERIMENT ?= 1
ifneq ($(WITH_DRAW_ONLY_EXPERIMENT),0)
ifneq ($(WITH_DRAW_ONLY_EXPERIMENT),1)
$(error WITH_DRAW_ONLY_EXPERIMENT must be 0 or 1)
endif
endif
CPPFLAGS += -DWITH_DRAW_ONLY_EXPERIMENT=$(WITH_DRAW_ONLY_EXPERIMENT)
ifeq ($(WITH_DRAW_ONLY_EXPERIMENT),1)
CPPFLAGS += -DKWFPS_NATIVE_RUNTIME_TESTING
endif
ifneq ($(WITH_PACING_INTEGRATION),0)
ifneq ($(WITH_PACING_INTEGRATION),1)
$(error WITH_PACING_INTEGRATION must be 0 or 1)
endif
endif
CPPFLAGS += -DWITH_PACING_INTEGRATION=$(WITH_PACING_INTEGRATION)
ifeq ($(WITH_PACING_INTEGRATION),1)
ifeq ($(wildcard $(PACING_INTEGRATION_HEADER)),)
$(error Set PACING_SDK_ROOT to the optional provider repository)
endif
CPPFLAGS += -I"$(PACING_SDK_ROOT)/include"
endif
INTEGRATION_SETTINGS := PACING=$(WITH_PACING_INTEGRATION):$(PACING_SDK_ROOT) DRAW_EXPERIMENT=$(WITH_DRAW_ONLY_EXPERIMENT)

CFLAGS := $(filter-out -Wpedantic,$(CFLAGS))
FPS_SOURCES := \
    src/adapter.c \
    src/memory_patch.c \
    src/runtime/config.c \
    src/runtime/game_patches.c \
    src/runtime/log.c
DRAW_EXPERIMENT_SOURCES := \
    src/runtime/draw_only_layout.c \
    src/runtime/draw_native_bridge.c \
    src/runtime/draw_native_scheduler.c \
    src/runtime/draw_native_runtime.c \
    src/runtime/draw_camera_bridge.c \
    src/runtime/draw_render_core.c
ifeq ($(WITH_DRAW_ONLY_EXPERIMENT),1)
FPS_SOURCES += $(DRAW_EXPERIMENT_SOURCES)
endif
FPS_OBJECTS := $(call objects,$(FPS_SOURCES))
ALL_OBJECTS := $(sort $(FPS_OBJECTS))
BIN_TARGETS := $(BIN_DIR)/kw_fps_patch.dll
CONFIG_INPUTS := $(wildcard $(REPO_ROOT)/config/*)
CONFIG_TARGETS := $(patsubst $(REPO_ROOT)/config/%,$(CONFIG_DIR)/%,$(CONFIG_INPUTS))
.PHONY: all config developer clean test-config-build test-draw-camera-motion test-draw-camera-bridge-build test-draw-tilt-cache test-render-clock-build test-stall-guard test-draw-budget test-draw-clock test-draw-scratch test-draw-interpolation \
    test-draw-layout-build test-draw-hook-transaction test-draw-native-plan-build test-draw-render-core test-draw-render-core-build \
    test-draw-native-bridge-build test-draw-native-scheduler test-draw-native-scheduler-build test-draw-native-runtime-build test-draw-simulation-guard test-draw-matrix-entry-build
all: $(BIN_DIR)/kw_fps_patch.dll config
developer: $(BIN_TARGETS) config
config: $(CONFIG_TARGETS)
test-stall-guard:
	@mkdir -p "$(OUT_DIR)/tests"
	$(CC) -std=c11 -O2 -Wall -Wextra -Werror "$(REPO_ROOT)/tests/test_stall_guard.c" -o "$(OUT_DIR)/tests/test_stall_guard"
	"$(OUT_DIR)/tests/test_stall_guard"
test-draw-budget:
	@mkdir -p "$(OUT_DIR)/tests"
	$(CC) -std=c11 -O2 -Wall -Wextra -Werror "$(REPO_ROOT)/tests/test_draw_budget.c" -o "$(OUT_DIR)/tests/test_draw_budget"
	"$(OUT_DIR)/tests/test_draw_budget"
test-draw-simulation-guard:
	@mkdir -p "$(OUT_DIR)/tests"
	$(CC) -std=c11 -O2 -Wall -Wextra -Werror "$(REPO_ROOT)/tests/test_draw_simulation_guard.c" -o "$(OUT_DIR)/tests/test_draw_simulation_guard"
	"$(OUT_DIR)/tests/test_draw_simulation_guard"
test-draw-matrix-entry-build: $(OUT_DIR)/tests/test_draw_matrix_entry.exe

test-config-build: $(OUT_DIR)/tests/test_config.exe

test-draw-tilt-cache:
	@mkdir -p "$(OUT_DIR)/tests"
	$(CC) -std=c11 -O2 -Wall -Wextra -Werror "$(REPO_ROOT)/tests/test_draw_tilt_cache.c" -o "$(OUT_DIR)/tests/test_draw_tilt_cache"
	"$(OUT_DIR)/tests/test_draw_tilt_cache"

test-draw-camera-motion:
	@mkdir -p "$(OUT_DIR)/tests"
	$(CC) -std=c11 -O2 -Wall -Wextra -Werror "$(REPO_ROOT)/tests/test_draw_camera_motion.c" -lm -o "$(OUT_DIR)/tests/test_draw_camera_motion"
	"$(OUT_DIR)/tests/test_draw_camera_motion"

test-draw-camera-bridge-build: $(OUT_DIR)/tests/test_draw_camera_bridge.exe

$(OUT_DIR)/tests/test_draw_camera_bridge.exe: $(REPO_ROOT)/tests/test_draw_camera_bridge.c \
    $(REPO_ROOT)/src/runtime/draw_camera_bridge.c $(wildcard $(REPO_ROOT)/src/runtime/*.h)
	@mkdir -p "$(@D)"
	$(WINDOWS_CC) $(CPPFLAGS) $(CFLAGS) -static "$<" -lm -o "$@"

$(OUT_DIR)/tests/test_config.exe: $(REPO_ROOT)/tests/test_config.c $(REPO_ROOT)/src/runtime/config.c
	@mkdir -p "$(OUT_DIR)/tests"
	$(WINDOWS_CC) $(CPPFLAGS) $(CFLAGS) -static "$(REPO_ROOT)/tests/test_config.c" \
	    "$(REPO_ROOT)/src/runtime/config.c" -o "$@"

$(OUT_DIR)/tests/test_draw_matrix_entry.exe: $(REPO_ROOT)/tests/test_draw_matrix_entry.c $(REPO_ROOT)/src/runtime/draw_only_layout.c $(KWMOD_TIMING_LIB)
	@mkdir -p "$(OUT_DIR)/tests"
	$(WINDOWS_CC) $(CPPFLAGS) $(CFLAGS) -DKWFPS_LAYOUT_TESTING -static \
	    "$(REPO_ROOT)/tests/test_draw_matrix_entry.c" "$(REPO_ROOT)/src/runtime/draw_only_layout.c" $(KWMOD_TIMING_LIB) -lwinmm -o "$@"
test-draw-clock:
	@mkdir -p "$(OUT_DIR)/tests"
	$(CC) -std=c11 -O2 -Wall -Wextra -Werror "$(REPO_ROOT)/tests/test_draw_clock.c" -o "$(OUT_DIR)/tests/test_draw_clock"
	"$(OUT_DIR)/tests/test_draw_clock"
test-draw-scratch:
	@mkdir -p "$(OUT_DIR)/tests"
	$(CC) -std=c11 -O2 -Wall -Wextra -Werror "$(REPO_ROOT)/tests/test_draw_scratch.c" -o "$(OUT_DIR)/tests/test_draw_scratch"
	"$(OUT_DIR)/tests/test_draw_scratch"
test-draw-interpolation:
	@mkdir -p "$(OUT_DIR)/tests"
	$(CC) -std=c11 -O2 -Wall -Wextra -Werror "$(REPO_ROOT)/tests/test_draw_interpolation.c" -o "$(OUT_DIR)/tests/test_draw_interpolation"
	"$(OUT_DIR)/tests/test_draw_interpolation"
test-draw-hook-transaction:
	@mkdir -p "$(OUT_DIR)/tests"
	$(CC) -std=c11 -O2 -Wall -Wextra -Werror -I"$(KWMOD_SDK_ROOT)/include" \
	    "$(REPO_ROOT)/tests/test_draw_hook_transaction.c" -o "$(OUT_DIR)/tests/test_draw_hook_transaction"
	"$(OUT_DIR)/tests/test_draw_hook_transaction"
test-draw-render-core:
	@mkdir -p "$(OUT_DIR)/tests"
	$(CC) -std=c11 -O2 -Wall -Wextra -Werror "$(REPO_ROOT)/tests/test_draw_render_core.c" \
	    "$(REPO_ROOT)/src/runtime/draw_render_core.c" -o "$(OUT_DIR)/tests/test_draw_render_core"
	"$(OUT_DIR)/tests/test_draw_render_core"
test-draw-native-scheduler:
	@mkdir -p "$(OUT_DIR)/tests"
	$(CC) -std=c11 -O2 -Wall -Wextra -Werror "$(REPO_ROOT)/tests/test_draw_native_scheduler.c" \
	    "$(REPO_ROOT)/src/runtime/draw_native_scheduler.c" -o "$(OUT_DIR)/tests/test_draw_native_scheduler"
	"$(OUT_DIR)/tests/test_draw_native_scheduler"
test-draw-native-scheduler-build: $(OUT_DIR)/tests/test_draw_native_scheduler.exe
$(OUT_DIR)/tests/test_draw_native_scheduler.exe: $(REPO_ROOT)/tests/test_draw_native_scheduler.c \
    $(REPO_ROOT)/src/runtime/draw_native_scheduler.c $(REPO_ROOT)/src/runtime/draw_native_scheduler.h
	@mkdir -p "$(@D)"
	$(WINDOWS_CC) $(CPPFLAGS) $(CFLAGS) -static "$(REPO_ROOT)/tests/test_draw_native_scheduler.c" \
	    "$(REPO_ROOT)/src/runtime/draw_native_scheduler.c" -o "$@"
test-draw-render-core-build: $(OUT_DIR)/tests/test_draw_render_core.exe
$(OUT_DIR)/tests/test_draw_render_core.exe: $(REPO_ROOT)/tests/test_draw_render_core.c \
    $(REPO_ROOT)/src/runtime/draw_render_core.c $(wildcard $(REPO_ROOT)/src/runtime/*.h)
	@mkdir -p "$(@D)"
	$(WINDOWS_CC) $(CPPFLAGS) $(CFLAGS) -static "$(REPO_ROOT)/tests/test_draw_render_core.c" \
	    "$(REPO_ROOT)/src/runtime/draw_render_core.c" -o "$@"
DRAW_LAYOUT_TEST := $(OUT_DIR)/tests/test_draw_only_layout.exe
test-draw-layout-build: $(DRAW_LAYOUT_TEST)
test-draw-native-plan-build: $(OUT_DIR)/tests/test_draw_native_plan.exe
test-draw-native-bridge-build: $(OUT_DIR)/tests/test_draw_native_bridge.exe
test-draw-native-runtime-build: $(OUT_DIR)/tests/test_draw_native_runtime.exe
$(OUT_DIR)/tests/test_draw_native_runtime.exe: $(REPO_ROOT)/tests/test_draw_native_runtime.c \
    $(REPO_ROOT)/src/runtime/draw_native_runtime.c $(REPO_ROOT)/src/runtime/draw_native_bridge.c \
    $(REPO_ROOT)/src/runtime/draw_native_scheduler.c $(REPO_ROOT)/src/runtime/draw_render_core.c $(REPO_ROOT)/src/runtime/draw_camera_bridge.c \
    $(wildcard $(REPO_ROOT)/src/runtime/*.h) $(KWMOD_SDK_ROOT)/src/timing/common.c
	@mkdir -p "$(@D)"
	$(WINDOWS_CC) $(CPPFLAGS) $(CFLAGS) -static "$(REPO_ROOT)/tests/test_draw_native_runtime.c" \
	    "$(REPO_ROOT)/src/runtime/draw_native_bridge.c" "$(REPO_ROOT)/src/runtime/draw_native_scheduler.c" \
	    "$(REPO_ROOT)/src/runtime/draw_render_core.c" "$(REPO_ROOT)/src/runtime/draw_camera_bridge.c" "$(KWMOD_SDK_ROOT)/src/timing/common.c" -lwinmm -lm -o "$@"
$(OUT_DIR)/tests/test_draw_native_bridge.exe: $(REPO_ROOT)/tests/test_draw_native_bridge.c \
    $(REPO_ROOT)/src/runtime/draw_native_bridge.c $(REPO_ROOT)/src/runtime/draw_render_core.c $(REPO_ROOT)/src/runtime/draw_camera_bridge.c \
    $(wildcard $(REPO_ROOT)/src/runtime/*.h)
	@mkdir -p "$(@D)"
	$(WINDOWS_CC) $(CPPFLAGS) $(CFLAGS) -static "$(REPO_ROOT)/tests/test_draw_native_bridge.c" \
	    "$(REPO_ROOT)/src/runtime/draw_render_core.c" "$(REPO_ROOT)/src/runtime/draw_camera_bridge.c" -lm -o "$@"
$(OUT_DIR)/tests/test_draw_native_plan.exe: $(REPO_ROOT)/tests/test_draw_native_plan.c $(REPO_ROOT)/tests/patch_tools_fixture.h \
    $(wildcard $(REPO_ROOT)/src/runtime/*.h) $(KWMOD_SDK_ROOT)/include/kwf/patch_tools.h \
    $(KWMOD_SDK_ROOT)/src/core/core.c $(KWMOD_SDK_ROOT)/src/core/patch_tools.c
	@mkdir -p "$(@D)"
	$(WINDOWS_CC) $(CPPFLAGS) $(CFLAGS) -static -I"$(KWMOD_SDK_ROOT)" "$<" \
	    "$(KWMOD_SDK_ROOT)/src/core/core.c" "$(KWMOD_SDK_ROOT)/src/core/patch_tools.c" -o "$@"
$(DRAW_LAYOUT_TEST): $(REPO_ROOT)/tests/test_draw_only_layout.c $(REPO_ROOT)/src/runtime/draw_only_layout.c \
    $(REPO_ROOT)/src/runtime/draw_only_layout.h $(KWMOD_TIMING_LIB)
	@mkdir -p "$(@D)"
	$(WINDOWS_CC) $(CPPFLAGS) $(CFLAGS) -DKWFPS_LAYOUT_TESTING -static \
	    "$(REPO_ROOT)/tests/test_draw_only_layout.c" "$(REPO_ROOT)/src/runtime/draw_only_layout.c" $(KWMOD_TIMING_LIB) -lwinmm -o "$@"
RENDER_CLOCK_TEST := $(OUT_DIR)/tests/test_render_clock.exe
test-render-clock-build: $(RENDER_CLOCK_TEST)
$(RENDER_CLOCK_TEST): $(REPO_ROOT)/tests/test_render_clock.c $(REPO_ROOT)/src/runtime/game_patches.c \
    $(wildcard $(REPO_ROOT)/src/runtime/*.h) $(KWMOD_SDK_ROOT)/include/kwengine/timing/game_layout.h
	@mkdir -p "$(@D)"
	$(WINDOWS_CC) $(CPPFLAGS) $(CFLAGS) -static -ffunction-sections -fdata-sections -Wl,--gc-sections \
	    "$(REPO_ROOT)/tests/test_render_clock.c" -lwinmm -lm -o "$@"
$(CONFIG_DIR)/%: $(REPO_ROOT)/config/%
	@mkdir -p "$(@D)"
	cp "$<" "$@"
ENGINE_ARTIFACTS := $(KWMOD_TIMING_LIB)
include $(KWMOD_SDK_ROOT)/mk/sdk_dependencies.mk
$(ENGINE_ARTIFACTS): | $(SDK_ARTIFACT_STAMP)
	@test -f "$@"
$(BIN_DIR)/kw_fps_patch.dll: $(FPS_OBJECTS) $(KWMOD_TIMING_LIB) $(REPO_ROOT)/Makefile
	@mkdir -p "$(@D)"
	$(WINDOWS_CC) $(DLL_FLAGS) $(FPS_OBJECTS) $(KWMOD_TIMING_LIB) -lwinmm -lm -o "$@"
clean:
	$(RM) $(BIN_TARGETS) $(ALL_OBJECTS) $(ALL_OBJECTS:.o=.d) $(CONFIG_TARGETS) $(RENDER_CLOCK_TEST) $(DRAW_LAYOUT_TEST) \
	    "$(OUT_DIR)/tests/test_stall_guard" "$(OUT_DIR)/tests/test_draw_budget" "$(OUT_DIR)/tests/test_draw_clock" \
	    "$(OUT_DIR)/tests/test_draw_scratch"
	$(RM) $(call objects,$(DRAW_EXPERIMENT_SOURCES)) $(patsubst %.o,%.d,$(call objects,$(DRAW_EXPERIMENT_SOURCES)))
	$(RM) "$(OUT_DIR)/tests/test_draw_interpolation"
	$(RM) "$(OUT_DIR)/tests/test_draw_hook_transaction"
	$(RM) "$(OUT_DIR)/tests/test_draw_native_plan.exe"
	$(RM) "$(OUT_DIR)/tests/test_draw_render_core"
	$(RM) "$(OUT_DIR)/tests/test_draw_render_core.exe"
	$(RM) "$(OUT_DIR)/tests/test_draw_native_bridge.exe"
	$(RM) "$(OUT_DIR)/tests/test_draw_native_scheduler"
	$(RM) "$(OUT_DIR)/tests/test_draw_native_scheduler.exe"
	$(RM) "$(OUT_DIR)/tests/test_draw_native_runtime.exe"
	$(RM) "$(OUT_DIR)/tests/test_patch_service" "$(OUT_DIR)/tests/test_camera_patch_service.exe"
-include $(ALL_OBJECTS:.o=.d)

BUNDLE_FILES := $(BIN_DIR)/kw_fps_patch.dll=plugins/kw_fps_patch.dll \
    $(REPO_ROOT)/config/kw_fps_patch.kwplugin=plugins/kw_fps_patch.kwplugin \
    $(REPO_ROOT)/config/kw_fps_patch.ini=plugins/kw_fps_patch.ini
include $(KWMOD_SDK_ROOT)/mk/bundle.mk

include $(KWMOD_SDK_ROOT)/mk/integration.mk

.PHONY: test-patch-service
test-patch-service:
	@mkdir -p "$(OUT_DIR)/tests"
	$(CC) -std=c11 -O2 -Wall -Wextra -Werror -I"$(KWMOD_SDK_ROOT)/include" -I"$(KWMOD_SDK_ROOT)" \
	    "$(REPO_ROOT)/tests/test_patch_service.c" "$(KWMOD_SDK_ROOT)/src/core/core.c" "$(KWMOD_SDK_ROOT)/src/core/patch_tools.c" \
	    -o "$(OUT_DIR)/tests/test_patch_service"
	"$(OUT_DIR)/tests/test_patch_service"

.PHONY: test-camera-patch-service-build
test-camera-patch-service-build: $(OUT_DIR)/tests/test_camera_patch_service.exe
$(OUT_DIR)/tests/test_camera_patch_service.exe: $(REPO_ROOT)/tests/test_camera_patch_service.c \
    $(REPO_ROOT)/tests/patch_tools_fixture.h $(REPO_ROOT)/src/runtime/draw_only_layout.c \
    $(wildcard $(REPO_ROOT)/src/runtime/*.h) $(KWMOD_SDK_ROOT)/src/core/core.c $(KWMOD_SDK_ROOT)/src/core/patch_tools.c $(KWMOD_TIMING_LIB)
	@mkdir -p "$(@D)"
	$(WINDOWS_CC) $(CPPFLAGS) $(CFLAGS) -DKWFPS_LAYOUT_TESTING -static -I"$(KWMOD_SDK_ROOT)" \
	    "$(REPO_ROOT)/tests/test_camera_patch_service.c" "$(REPO_ROOT)/src/runtime/draw_only_layout.c" \
	    "$(KWMOD_SDK_ROOT)/src/core/core.c" "$(KWMOD_SDK_ROOT)/src/core/patch_tools.c" $(KWMOD_TIMING_LIB) -lwinmm -o "$@"
