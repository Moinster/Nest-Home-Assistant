# Host build:   make
# Nest build:   make CROSS=arm-none-linux-gnueabi- BUILD=build-arm
# Tests (host): make test
CROSS  ?=
CC     := $(CROSS)gcc
STRIP  := $(CROSS)strip
BUILD  ?= build
CFLAGS ?= -O2
CFLAGS += -std=gnu99 -Wall -Wextra -Wno-unused-parameter
INC    := -Isrc -Ithird_party -DLV_CONF_INCLUDE_SIMPLE
LDLIBS += -lm -lrt

# Our code
SRCS := $(wildcard src/*.c)
OBJS := $(patsubst src/%.c,$(BUILD)/%.o,$(SRCS))

# Vendored LVGL v8.3.11 (third_party/lvgl/VERSION). Built with relaxed warnings:
# it is upstream code, and the 2008 toolchain warns about things newer GCCs accept.
LVGL_SRCS  := $(shell find third_party/lvgl/src -name '*.c')
LVGL_OBJS  := $(patsubst third_party/%.c,$(BUILD)/%.o,$(LVGL_SRCS))
LVGL_CFLAGS := -O2 -std=gnu99 -w

BIN  := $(BUILD)/nest-ha

all: $(BIN)

$(BUILD)/%.o: src/%.c src/*.h | $(BUILD)
	$(CC) $(CFLAGS) $(INC) -c $< -o $@

$(BUILD)/lvgl/%.o: third_party/lvgl/%.c src/lv_conf.h
	@mkdir -p $(dir $@)
	@$(CC) $(LVGL_CFLAGS) $(INC) -c $< -o $@

$(BIN): $(OBJS) $(LVGL_OBJS)
	$(CC) $(LDFLAGS) $^ -o $@ $(LDLIBS)
	$(STRIP) $@

$(BUILD):
	mkdir -p $@

# Protocol unit tests (host only)
TEST := $(BUILD)/test_bp_proto
$(TEST): tests/test_bp_proto.c src/bp_proto.c src/bp_proto.h | $(BUILD)
	$(CC) $(CFLAGS) tests/test_bp_proto.c src/bp_proto.c -o $@ -lm

TEST_LINK := $(BUILD)/test_backend_link
$(TEST_LINK): tests/test_backend_link.c src/backend_nest.c src/bp_proto.c src/*.h | $(BUILD)
	$(CC) $(CFLAGS) $(INC) tests/test_backend_link.c src/backend_nest.c src/bp_proto.c -o $@ -lm -lutil

TEST_UI := $(BUILD)/test_ui_model
$(TEST_UI): tests/test_ui_model.c src/json.c src/ui_model.c src/json.h src/ui_model.h | $(BUILD)
	$(CC) $(CFLAGS) tests/test_ui_model.c src/json.c src/ui_model.c -o $@

TEST_FLOW := $(BUILD)/test_ui_flow
$(TEST_FLOW): tests/test_ui_flow.c src/ui.c src/ui_weather.c src/disp.c src/ui_model.c src/json.c src/net.c src/websetup.c src/settings.c src/*.h $(LVGL_OBJS) | $(BUILD)
	$(CC) $(CFLAGS) $(INC) tests/test_ui_flow.c src/ui.c src/ui_weather.c src/disp.c src/ui_model.c src/json.c src/net.c src/websetup.c src/settings.c $(LVGL_OBJS) -o $@ $(LDLIBS)

TEST_RING := $(BUILD)/test_ring
$(TEST_RING): tests/test_ring.c src/backend_nest.c src/bp_proto.c src/*.h | $(BUILD)
	$(CC) $(CFLAGS) $(INC) tests/test_ring.c src/backend_nest.c src/bp_proto.c -o $@ -lm

TEST_SET := $(BUILD)/test_settings
$(TEST_SET): tests/test_settings.c src/settings.c src/net.c src/websetup.c src/*.h | $(BUILD)
	$(CC) $(CFLAGS) $(INC) tests/test_settings.c src/settings.c src/net.c src/websetup.c -o $@

TEST_BOOTWIN := $(BUILD)/test_bootwin
$(TEST_BOOTWIN): tests/test_bootwin.c src/bootwin.c src/bootwin.h | $(BUILD)
	$(CC) $(CFLAGS) $(INC) tests/test_bootwin.c src/bootwin.c -o $@ -lrt

TEST_UPDATE := $(BUILD)/test_update
$(TEST_UPDATE): tests/test_update.c src/update.c src/json.c src/update.h src/json.h | $(BUILD)
	$(CC) $(CFLAGS) $(INC) tests/test_update.c src/update.c src/json.c -o $@ -lrt

test: $(TEST) $(TEST_LINK) $(TEST_UI) $(TEST_FLOW) $(TEST_RING) $(TEST_SET) $(TEST_BOOTWIN) $(TEST_UPDATE)
	./$(TEST) tests/fixtures
	./$(TEST_LINK) tests/fixtures
	./$(TEST_UI)
	./$(TEST_FLOW)
	./$(TEST_RING)
	./$(TEST_SET)
	./$(TEST_BOOTWIN)
	./$(TEST_UPDATE)

# Render every screen with sample data (headless) to $(SHOTS)/*.png
SHOTS ?= $(BUILD)/screenshots
screenshots: $(BIN)
	mkdir -p $(SHOTS)
	./$(BIN) --screenshots $(SHOTS)

clean:
	rm -rf build build-arm

.PHONY: all clean test screenshots
