# system-v8 (frente C da v8.0): luzsys + UI v8. Host + ARMv7 estatico.
# Nada aqui monta kit nem toca no aparelho; ver README.md.
CC ?= gcc
ARM_CC ?= arm-linux-gnueabihf-gcc
CFLAGS ?= -O2 -std=c11 -Wall -Wextra
ARMFLAGS = -march=armv7-a -mtune=cortex-a8 -mfpu=neon -mfloat-abi=hard -static
TERM = ../ui-test/src/term_v7.c
STATE = /tmp/luzos-v8-preview-state

all: build/luzsys build/n81-ui-v8
arm: build/luzsys-arm build/n81-ui-arm-v8

build/luzsys: src/luzsys_cli.c src/luzsys.c src/luzsys.h
	mkdir -p build
	$(CC) $(CFLAGS) -Werror -o $@ src/luzsys_cli.c src/luzsys.c

build/n81-ui-v8: ui/n81_ui_v8.c ui/luz_v8_state.inc ui/luz_v8_screens.inc \
		ui/luz_v8_keys.inc src/luzsys.c src/luzsys.h $(TERM)
	mkdir -p build
	$(CC) $(CFLAGS) -I../ui-test/src -o $@ ui/n81_ui_v8.c src/luzsys.c \
		$(TERM) -lm

# Estatico: roda no initramfs Alpine (musl) sem depender da libc do host.
build/luzsys-arm: src/luzsys_cli.c src/luzsys.c src/luzsys.h
	mkdir -p build
	$(ARM_CC) $(CFLAGS) -Werror $(ARMFLAGS) -o $@ src/luzsys_cli.c src/luzsys.c
	arm-linux-gnueabihf-strip $@

build/n81-ui-arm-v8: ui/n81_ui_v8.c ui/luz_v8_state.inc \
		ui/luz_v8_screens.inc ui/luz_v8_keys.inc src/luzsys.c \
		src/luzsys.h $(TERM)
	mkdir -p build
	$(ARM_CC) $(CFLAGS) $(ARMFLAGS) -I../ui-test/src -o $@ \
		ui/n81_ui_v8.c src/luzsys.c $(TERM) -lm
	arm-linux-gnueabihf-strip $@

# Regenera a UI v8 a partir da v5 (a v5 nunca e tocada)
ui-v8:
	cp ../ui-test/src/n81_ui_v5.c ui/n81_ui_v8.c
	python3 tools/apply_ui_v8_patch.py

test:
	./tests/run_tests.sh

preview: build/n81-ui-v8
	mkdir -p preview
	rm -rf $(STATE)
	LUZOS_STATE_DIR=$(STATE) LUZOS_CATALOG_DIR=$(CURDIR)/catalog \
	  ./build/n81-ui-v8 --mock --theme ../ui-test/themes/aurora.json \
	  --wallpaper ../ui-test/wallpapers/noite-violeta.ppm --time 13:44 \
	  --screen app:8 --out preview/wifi-v8.png
	LUZOS_STATE_DIR=$(STATE) LUZOS_CATALOG_DIR=$(CURDIR)/catalog \
	  ./build/n81-ui-v8 --mock --theme ../ui-test/themes/aurora.json \
	  --wallpaper ../ui-test/wallpapers/noite-violeta.ppm --time 13:44 \
	  --wifi-senha --out preview/wifi-senha-v8.png
	LUZOS_STATE_DIR=$(STATE) LUZOS_CATALOG_DIR=$(CURDIR)/catalog \
	  ./build/n81-ui-v8 --mock --theme ../ui-test/themes/aurora.json \
	  --wallpaper ../ui-test/wallpapers/noite-violeta.ppm --time 13:44 \
	  --screen app:8 --keys enter,type:senha-certa-123,enter \
	  --out preview/wifi-conectado-v8.png
	LUZOS_STATE_DIR=$(STATE) LUZOS_CATALOG_DIR=$(CURDIR)/catalog \
	  ./build/n81-ui-v8 --mock --theme ../ui-test/themes/aurora.json \
	  --wallpaper ../ui-test/wallpapers/noite-violeta.ppm --time 13:44 \
	  --screen app:10 --out preview/loja-v8.png
	LUZOS_STATE_DIR=$(STATE) LUZOS_CATALOG_DIR=$(CURDIR)/catalog \
	  ./build/n81-ui-v8 --mock --theme ../ui-test/themes/aurora.json \
	  --wallpaper ../ui-test/wallpapers/noite-violeta.ppm --time 13:44 \
	  --screen app:11 --keys enter \
	  --out preview/sistema-diagnostico-v8.png
	LUZOS_STATE_DIR=$(STATE) LUZOS_CATALOG_DIR=$(CURDIR)/catalog \
	  ./build/n81-ui-v8 --mock --theme ../ui-test/themes/aurora.json \
	  --wallpaper ../ui-test/wallpapers/noite-violeta.ppm --time 13:44 \
	  --gesture control --out preview/central-controle-v8.png
	ls -lh preview/

check: all arm test preview
	file build/luzsys build/n81-ui-v8 build/luzsys-arm build/n81-ui-arm-v8
	ls -lh build/

clean:
	rm -rf build
