CFLAGS   ?= -O2
PREFIX   ?= $(HOME)/.local
WARNINGS := -std=c11 -Wall -Wextra -Wpedantic -Wshadow -Wconversion -Wstrict-prototypes
SANITIZE := -g -O1 -fsanitize=address,undefined -fno-sanitize-recover=all
LIBS     := -framework CoreFoundation -framework IOKit -lobjc

SRC     := $(wildcard src/*.c)
HEADERS := $(wildcard src/*.h)
TESTED  := src/limit.c src/battlimit.c src/describe.c src/smc.c

build/battcap: $(SRC) $(HEADERS) Makefile
	@mkdir -p build
	$(CC) $(WARNINGS) $(CFLAGS) $(SRC) $(LIBS) -o $@

build/test: tests/test.c $(TESTED) $(HEADERS) Makefile
	@mkdir -p build
	$(CC) $(WARNINGS) -Werror $(SANITIZE) -Isrc tests/test.c $(TESTED) -framework CoreFoundation -o $@

# Uses a fake Mac. Never changes real charging settings.
.PHONY: test
test: build/test
	./build/test

.PHONY: install
install: build/battcap
	install -d "$(PREFIX)/bin"
	install -m 755 build/battcap "$(PREFIX)/bin/battcap"

.PHONY: uninstall
uninstall:
	$(RM) "$(PREFIX)/bin/battcap"

.PHONY: clean
clean:
	$(RM) build/battcap build/test
