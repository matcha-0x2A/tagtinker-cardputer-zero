CC ?= gcc
CFLAGS ?= -O2 -Wall -Wextra -Werror -std=c11 -D_POSIX_C_SOURCE=200809L
LDFLAGS ?= -lm

SRCS = \
	src/main.c \
	src/proto/tagtinker_proto.c \
	src/ir/bcm2837_ir.c \
	src/bmp/bmp_loader.c

OBJS = $(patsubst src/%.c,build/%.o,$(SRCS))
TARGET = tagtinker

.PHONY: all clean test

all: $(TARGET)

$(TARGET): $(OBJS)
	$(CC) $(CFLAGS) -o $@ $^ $(LDFLAGS)

build/%.o: src/%.c
	@mkdir -p $(dir $@)
	$(CC) $(CFLAGS) -Isrc -c $< -o $@

clean:
	rm -rf build $(TARGET)

test: $(TARGET)
	./$(TARGET) info 22013391234567890 || true
	./$(TARGET) --dry-run debug
	./$(TARGET) --dry-run led broadcast green 5
