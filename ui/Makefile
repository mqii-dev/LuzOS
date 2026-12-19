# n81-ui: interface de teste (host + ARMv7 estatico p/ Alpine/initramfs)
CC ?= gcc
ARM_CC ?= arm-linux-gnueabihf-gcc
CFLAGS ?= -O2 -std=c11 -Wall -Wextra
LDLIBS = -lm

all: build/n81-ui build/n81-ui-arm

build/n81-ui: src/n81_ui.c
	mkdir -p build
	$(CC) $(CFLAGS) -o $@ $< $(LDLIBS)

# Estatico: roda no initramfs Alpine (musl) sem depender da libc do host.
build/n81-ui-arm: src/n81_ui.c
	mkdir -p build
	$(ARM_CC) $(CFLAGS) -march=armv7-a -mtune=cortex-a8 -mfpu=neon -mfloat-abi=hard -static -o $@ $< $(LDLIBS)
	arm-linux-gnueabihf-strip $@

preview: build/n81-ui
	./build/n81-ui --theme themes/aurora.json --time 13:44 --date "DOM, 13 DE DEZEMBRO" --preview preview
	./build/n81-ui --theme themes/claro-menta.json --time 09:41 --screen home --out preview/home-claro.png
	python3 tools/make_gif.py preview/anim preview/animacao.gif || echo "sem PIL: quadros em preview/anim/"

check: all preview
	file build/n81-ui build/n81-ui-arm
	ls -lh build/ preview/

clean:
	rm -rf build

# ---- v2: wallpaper PPM, troca de tema no app, fonte suavizada ----
all-v2: build/n81-ui-v2 build/n81-ui-arm-v2

build/n81-ui-v2: src/n81_ui_v2.c
	mkdir -p build
	$(CC) $(CFLAGS) -o $@ $< $(LDLIBS)

build/n81-ui-arm-v2: src/n81_ui_v2.c
	mkdir -p build
	$(ARM_CC) $(CFLAGS) -march=armv7-a -mtune=cortex-a8 -mfpu=neon -mfloat-abi=hard -static -o $@ $< $(LDLIBS)
	arm-linux-gnueabihf-strip $@

wallpapers:
	python3 tools/make_wallpapers.py

preview-v2: build/n81-ui-v2
	mkdir -p preview-v2
	./build/n81-ui-v2 --theme themes/lagoa.json --time 13:44 --date "DOM, 13 DE DEZEMBRO" --screen lock --out preview-v2/lock-v2.png
	./build/n81-ui-v2 --theme themes/lagoa.json --time 13:44 --date "DOM, 13 DE DEZEMBRO" --screen home --out preview-v2/home-v2.png
	./build/n81-ui-v2 --theme themes/aurora.json --time 13:44 --screen app:10 --keys down --out preview-v2/temas-v2.png
	./build/n81-ui-v2 --theme themes/aurora.json --time 13:44 --date "DOM, 13 DE DEZEMBRO" --screen app:10 --keys down,down,enter,esc --out preview-v2/home-tema-trocado-v2.png
	./build/n81-ui-v2 --theme themes/aurora.json --wallpaper wallpapers/floresta.ppm --time 13:44 --date "DOM, 13 DE DEZEMBRO" --screen home --out preview-v2/home-wallpaper-v2.png

check-v2: all-v2 preview-v2
	./build/n81-ui-v2 --list-themes
	./build/n81-ui-v2 --list-wallpapers
	./build/n81-ui-v2 --theme themes/lagoa.json --export-theme /tmp/n81-tema-exportado.json && cat /tmp/n81-tema-exportado.json
	file build/n81-ui-v2 build/n81-ui-arm-v2
	ls -lh build/n81-ui-v2 build/n81-ui-arm-v2 preview-v2/ wallpapers/

# ---- v3 (LuzOS): icones escuros, botoes reais, Ajustes/Sobre ----
all-v3: build/n81-ui-v3 build/n81-ui-arm-v3

build/n81-ui-v3: src/n81_ui_v3.c
	mkdir -p build
	$(CC) $(CFLAGS) -o $@ $< $(LDLIBS)

build/n81-ui-arm-v3: src/n81_ui_v3.c
	mkdir -p build
	$(ARM_CC) $(CFLAGS) -march=armv7-a -mtune=cortex-a8 -mfpu=neon -mfloat-abi=hard -static -o $@ $< $(LDLIBS)
	arm-linux-gnueabihf-strip $@

preview-v3: build/n81-ui-v3
	mkdir -p preview-v3
	./build/n81-ui-v3 --theme themes/aurora.json --time 19:30 --date "SEX, 18 DE DEZEMBRO" --screen lock --out preview-v3/lock-v3.png
	./build/n81-ui-v3 --theme themes/aurora.json --time 19:30 --date "SEX, 18 DE DEZEMBRO" --screen home --out preview-v3/home-v3.png
	./build/n81-ui-v3 --theme themes/aurora.json --time 19:30 --screen app:0 --out preview-v3/ajustes-sobre-v3.png
	./build/n81-ui-v3 --theme themes/aurora.json --time 19:30 --screen app:1 --volume 72 --out preview-v3/volume-hud-v3.png
	./build/n81-ui-v3 --theme themes/aurora.json --screen sleep --out preview-v3/bloqueada-v3.png

check-v3: all-v3 preview-v3
	./build/n81-ui-v3 --theme themes/aurora.json --bench 60
	./build/n81-ui-v3 --theme themes/aurora.json --keys power,home,home,volup,enter,home --out /tmp/n81-keys-v3.png
	file build/n81-ui-v3 build/n81-ui-arm-v3

# ---- v4 (LuzOS v7): Terminal real + app Spotify ----
all-v4: build/n81-ui-v4 build/n81-ui-arm-v4
build/n81-ui-v4: src/n81_ui_v4.c src/term_v7.c src/term_v7.h
	mkdir -p build
	$(CC) $(CFLAGS) -o $@ src/n81_ui_v4.c src/term_v7.c $(LDLIBS)
build/n81-ui-arm-v4: src/n81_ui_v4.c src/term_v7.c src/term_v7.h
	mkdir -p build
	$(ARM_CC) $(CFLAGS) -march=armv7-a -mtune=cortex-a8 -mfpu=neon -mfloat-abi=hard -static -o $@ src/n81_ui_v4.c src/term_v7.c $(LDLIBS)
	arm-linux-gnueabihf-strip $@
preview-v4: build/n81-ui-v4
	mkdir -p preview-v4
	./build/n81-ui-v4 --theme themes/aurora.json --screen home --out preview-v4/home-v4.png
	./build/n81-ui-v4 --theme themes/aurora.json --screen app:2 --term-cmd "uname -a; ls /bin/sh" --out preview-v4/terminal-v4.png
	./build/n81-ui-v4 --theme themes/aurora.json --screen app:12 --out preview-v4/spotify-conectar.png
	./build/n81-ui-v4 --theme themes/aurora.json --screen app:12 --spot-tab 1 --out preview-v4/spotify-tocando.png
	./build/n81-ui-v4 --theme themes/aurora.json --screen app:12 --spot-tab 2 --out preview-v4/spotify-downloads.png
check-v4: all-v4 preview-v4
	file build/n81-ui-v4 build/n81-ui-arm-v4

# ---- v5 (LuzOS): gestos estilo iOS atual ----
all-v5: build/n81-ui-v5 build/n81-ui-arm-v5
build/n81-ui-v5: src/n81_ui_v5.c src/term_v7.c src/term_v7.h
	mkdir -p build
	$(CC) $(CFLAGS) -o $@ src/n81_ui_v5.c src/term_v7.c $(LDLIBS)
build/n81-ui-arm-v5: src/n81_ui_v5.c src/term_v7.c src/term_v7.h
	mkdir -p build
	$(ARM_CC) $(CFLAGS) -march=armv7-a -mtune=cortex-a8 -mfpu=neon -mfloat-abi=hard -static -o $@ src/n81_ui_v5.c src/term_v7.c $(LDLIBS)
	arm-linux-gnueabihf-strip $@
preview-v5: build/n81-ui-v5
	mkdir -p preview-v5
	./build/n81-ui-v5 --theme themes/aurora.json --wallpaper wallpapers/noite-violeta.ppm --screen home --out preview-v5/home-gestos.png
	./build/n81-ui-v5 --theme themes/aurora.json --wallpaper wallpapers/noite-violeta.ppm --gesture recents --out preview-v5/recentes.png
	./build/n81-ui-v5 --theme themes/aurora.json --wallpaper wallpapers/noite-violeta.ppm --gesture control --out preview-v5/central-controle.png
	./build/n81-ui-v5 --theme themes/aurora.json --wallpaper wallpapers/noite-violeta.ppm --gesture longpress:12 --out preview-v5/menu-toque-longo.png
check-v5: all-v5 preview-v5
	./build/n81-ui-v5 --gesture home
	./build/n81-ui-v5 --gesture back
	./build/n81-ui-v5 --theme themes/aurora.json --bench 60
	file build/n81-ui-v5 build/n81-ui-arm-v5
