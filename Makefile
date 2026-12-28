CC ?= gcc
VERSION ?= 0.3.3
CFLAGS ?= -O2 -Wall -Wextra -Werror -std=c11 -D_POSIX_C_SOURCE=200809L
LDFLAGS ?= -lm

SRCS = \
	src/main.c \
	src/proto/tagtinker_proto.c \
	src/ir/bcm2837_ir.c \
	src/bmp/bmp_loader.c \
	src/ui/fb_ui.c

OBJS = $(patsubst src/%.c,build/%.o,$(SRCS))
TARGET = tagtinker

PREFIX ?= /usr
BINDIR ?= $(PREFIX)/bin

.PHONY: all clean install install-applaunch install-sudoers install-deps uninstall test

all: $(TARGET)

$(TARGET): $(OBJS)
	$(CC) $(CFLAGS) -o $@ $^ $(LDFLAGS)

build/%.o: src/%.c
	@mkdir -p $(dir $@)
	$(CC) $(CFLAGS) -DTAGTINKER_VERSION=\"$(VERSION)\" -Isrc -c $< -o $@

install: $(TARGET)
	install -d $(DESTDIR)$(BINDIR)
	install -m 755 $(TARGET) $(DESTDIR)$(BINDIR)/$(TARGET)

install-applaunch: install
	install -d $(DESTDIR)/usr/share/APPLaunch/applications $(DESTDIR)/usr/share/APPLaunch/share/images
	install -m 644 assets/tagtinker.desktop $(DESTDIR)/usr/share/APPLaunch/applications/tagtinker.desktop
	install -m 644 assets/tagtinker.png $(DESTDIR)/usr/share/APPLaunch/share/images/tagtinker.png

install-sudoers:
	install -d $(DESTDIR)/etc/sudoers.d
	install -m 440 assets/tagtinker.sudoers $(DESTDIR)/etc/sudoers.d/tagtinker
	@if [ -z "$(DESTDIR)" ] && command -v visudo >/dev/null 2>&1; then visudo -cf /etc/sudoers.d/tagtinker; fi

install-deps:
	apt-get update && apt-get install -y zbar-tools

uninstall:
	rm -f $(DESTDIR)$(BINDIR)/$(TARGET)

clean:
	rm -rf build $(TARGET)

test: $(TARGET)
	./$(TARGET) info 22013391234567890 || true
	./$(TARGET) --dry-run debug
	./$(TARGET) --dry-run led broadcast green 5
