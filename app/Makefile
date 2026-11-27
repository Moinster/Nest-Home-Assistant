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

clean:
	rm -rf build build-arm

.PHONY: all clean
