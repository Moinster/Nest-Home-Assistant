# Host build:   make
# Nest build:   make CROSS=arm-none-linux-gnueabi- BUILD=build-arm
CROSS  ?=
CC     := $(CROSS)gcc
STRIP  := $(CROSS)strip
BUILD  ?= build
CFLAGS ?= -O2
CFLAGS += -std=gnu99 -Wall -Wextra -Wno-unused-parameter
LDLIBS += -lm

SRCS := $(wildcard src/*.c)
OBJS := $(patsubst src/%.c,$(BUILD)/%.o,$(SRCS))
BIN  := $(BUILD)/nest-ha

all: $(BIN)

$(BUILD)/%.o: src/%.c src/*.h | $(BUILD)
	$(CC) $(CFLAGS) -c $< -o $@

$(BIN): $(OBJS)
	$(CC) $(LDFLAGS) $^ -o $@ $(LDLIBS)
	$(STRIP) $@

$(BUILD):
	mkdir -p $@

# Protocol unit tests (host only): make test
TEST := $(BUILD)/test_bp_proto
$(TEST): tests/test_bp_proto.c src/bp_proto.c src/bp_proto.h | $(BUILD)
	$(CC) $(CFLAGS) tests/test_bp_proto.c src/bp_proto.c -o $@ -lm

TEST_LINK := $(BUILD)/test_backend_link
$(TEST_LINK): tests/test_backend_link.c src/backend_nest.c src/bp_proto.c src/*.h | $(BUILD)
	$(CC) $(CFLAGS) tests/test_backend_link.c src/backend_nest.c src/bp_proto.c -o $@ -lm -lutil

test: $(TEST) $(TEST_LINK)
	./$(TEST) tests/fixtures
	./$(TEST_LINK) tests/fixtures

clean:
	rm -rf build build-arm

.PHONY: all clean test
