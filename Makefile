# AIR-HOP build
#   make         build ./airhop-server
#   make clean   remove it

CC        = gcc
CFLAGS   ?= -Wall -Wextra -std=c11 -O2
CPPFLAGS += -D_POSIX_C_SOURCE=200809L

SRCS = src/server.c src/http.c src/auth.c src/pages.c src/progress.c src/hash.c
HDRS = src/http.h src/auth.h src/pages.h src/progress.h src/hash.h

airhop-server: $(SRCS) $(HDRS)
	$(CC) $(CPPFLAGS) $(CFLAGS) $(SRCS) -o $@

clean:
	rm -f airhop-server

.PHONY: clean
