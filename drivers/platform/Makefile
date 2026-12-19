# Makefile proprio dos esqueletos de plataforma S5L8930.
#
# Build externo isolado (verificacao, sem tocar na arvore principal):
#   make -C ~/workspace/ipod-touch4-linux/src/linux-apple-n90 \
#     O=~/workspace/ipod-touch4-linux/platform-prep/build/kernel-out \
#     ARCH=arm CROSS_COMPILE=arm-linux-gnueabihf- \
#     M=$PWD modules
# Sem Module.symvers (kernel do kit compilou so zImage dtbs), o
# modpost falha e o .ko nao linka; o .o compila. Ver ../README.md.
#
# Uso futuro in-tree: uma linha em drivers/gpio/Makefile
#   obj-$(CONFIG_GPIO_APPLE_S5L8930) += gpio-apple-s5l8930.o
# e uma em drivers/clk/Makefile
#   obj-$(CONFIG_CLK_APPLE_S5L8930_PMGR) += clk-apple-s5l8930-pmgr.o
obj-$(CONFIG_GPIO_APPLE_S5L8930) += gpio-apple-s5l8930.o
obj-$(CONFIG_CLK_APPLE_S5L8930_PMGR) += clk-apple-s5l8930-pmgr.o

# Build externo: os CONFIG_ acima nao existem na config do kit,
# entao cai para obj-m (so para verificar compilacao do .o).
ifeq ($(CONFIG_GPIO_APPLE_S5L8930),)
obj-m += gpio-apple-s5l8930.o
endif
ifeq ($(CONFIG_CLK_APPLE_S5L8930_PMGR),)
obj-m += clk-apple-s5l8930-pmgr.o
endif
