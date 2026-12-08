CC      ?= gcc
CFLAGS  ?= -O2 -Wall -Wextra -Wno-unused-parameter -Wno-missing-field-initializers -Wno-unused-function -std=gnu11
SRC     := $(wildcard src/*.c)
OBJ     := $(SRC:src/%.c=build/%.o)

all: gsplnk bigsrec gspa

gsplnk: $(OBJ)
	$(CC) $(CFLAGS) -o $@ $^

GSPASRC := $(wildcard src/gspa/*.c)
gspa: $(GSPASRC) src/gspa/gspa.h
	$(CC) $(CFLAGS) -o $@ $(GSPASRC)

bigsrec: src/bigsrec/bigsrec.c
	$(CC) $(CFLAGS) -o $@ $<

build/%.o: src/%.c src/gsplnk.h | build
	$(CC) $(CFLAGS) -c -o $@ $<

build:
	mkdir -p build

test: all
	sh tests/smoke.sh

win64:
	x86_64-w64-mingw32-gcc $(CFLAGS) -static -o gsplnk.exe $(SRC)
	x86_64-w64-mingw32-gcc $(CFLAGS) -static -o bigsrec.exe src/bigsrec/bigsrec.c
	x86_64-w64-mingw32-gcc $(CFLAGS) -static -o gspa.exe $(GSPASRC)

clean:
	rm -rf build gsplnk gsplnk.exe bigsrec bigsrec.exe gspa gspa.exe

.PHONY: all clean test win64
