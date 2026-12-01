CC ?= cc
CPPFLAGS += -D_POSIX_C_SOURCE=200809L -D_DEFAULT_SOURCE
CFLAGS ?= -O2 -std=c11 -Wall -Wextra -Wpedantic -Werror
SRCS := src/buf.c src/util.c src/hl.c src/render.c src/browser.c src/main.c
OBJS := $(SRCS:.c=.o)
BIN := md

all: $(BIN)

$(BIN): $(OBJS)
	$(CC) $(CPPFLAGS) $(CFLAGS) -o $@ $(OBJS)

%.o: %.c
	$(CC) $(CPPFLAGS) $(CFLAGS) -c $< -o $@

clean:
	rm -f $(OBJS) $(BIN)

install: $(BIN)
	install -Dm0755 $(BIN) $(DESTDIR)$(PREFIX)/bin/md

PREFIX ?= /usr/local
DESTDIR ?=
.PHONY: all clean install
