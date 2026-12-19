.PHONY: all fixtures test preview arm check clean
# Apps v8 do LuzOS: build host + ARMv7 estatico (musl via minirootfs
# Alpine ja presente na arvore), testes e previews.
# Nao monta kit e nao toca na UI v5.
CC ?= gcc
CFLAGS ?= -O2 -std=c11 -Wall -Wextra
SRC := src/luz_kb.c src/luz_zip.c src/app_calc.c src/app_notes.c \
       src/app_clock.c src/app_reader.c src/app_games.c \
       src/app_files.c src/app_music.c src/app_recorder.c
DEMO ?= /tmp/luz-v8-demo
ARM_CC ?= arm-linux-gnueabihf-gcc -march=armv7-a -mtune=cortex-a8 \
          -mfpu=neon -mfloat-abi=hard

all: build/test_apps build/preview_main

build/test_apps: tests/test_apps.c $(SRC) src/*.h
	mkdir -p build
	$(CC) $(CFLAGS) -o $@ tests/test_apps.c $(SRC) -lm

build/preview_main: preview/preview_main.c preview/font_glyphs.inc $(SRC) src/*.h
	mkdir -p build
	$(CC) $(CFLAGS) -o $@ preview/preview_main.c $(SRC) -lm

fixtures:
	python3 fixtures/make_fixtures.py $(DEMO)
	ffmpeg -v error -y -f lavfi -i "sine=frequency=440:duration=3" \
	  -metadata title="Luz da Manha" -metadata artist="LuzOS" \
	  -metadata album="LuzOS Demo" $(DEMO)/musica/luz-da-manha.mp3
	ffmpeg -v error -y -f lavfi -i "sine=frequency=554:duration=4" \
	  -metadata title="Luz da Tarde" -metadata artist="LuzOS" \
	  -metadata album="LuzOS Demo" $(DEMO)/musica/luz-da-tarde.mp3
	ffmpeg -v error -y -f lavfi -i "sine=frequency=659:duration=2" \
	  -metadata title="Luz da Noite" -metadata artist="Equipe LuzOS" \
	  -metadata album="LuzOS Demo" $(DEMO)/musica/luz-da-noite.mp3

test: build/test_apps fixtures
	./build/test_apps $(DEMO)

preview: build/preview_main fixtures
	./build/preview_main $(DEMO) preview
	ls -lh preview/*.png

# ARMv7 estatico: mesmo toolchain/flags do ui-test/Makefile
# (estatico p/ rodar no initramfs Alpine musl sem depender da libc).
arm:
	mkdir -p build
	$(ARM_CC) $(CFLAGS) -static -o build/test_apps-arm tests/test_apps.c $(SRC) -lm
	$(ARM_CC) $(CFLAGS) -static -o build/preview_main-arm preview/preview_main.c $(SRC) -lm
	arm-linux-gnueabihf-strip build/test_apps-arm build/preview_main-arm
	file build/test_apps-arm build/preview_main-arm
	ls -lh build/*-arm

	mkdir -p build
	$(ARM_CC) $(CFLAGS) -static -o build/test_apps-arm tests/test_apps.c $(SRC) -lm
	$(ARM_CC) $(CFLAGS) -static -o build/preview_main-arm preview/preview_main.c $(SRC) -lm
	file build/test_apps-arm build/preview_main-arm
	ls -lh build/*-arm

check: test preview arm

clean:
	rm -rf build
