# sdl2sample: a plain wuhb on the devkitPro SDL2 port. It links no Biscotti code.
#   make            builds sdl2sample.wuhb, .rpx and .elf here
ifeq ($(strip $(DEVKITPRO)),)
$(error set DEVKITPRO, for example /opt/devkitpro)
endif
ifeq ($(strip $(DEVKITPPC)),)
export DEVKITPPC := $(DEVKITPRO)/devkitPPC
endif

include $(DEVKITPRO)/wut/share/wut_rules

TARGET := sdl2sample
PORTLIBS := $(DEVKITPRO)/portlibs/wiiu $(DEVKITPRO)/portlibs/ppc
CFLAGS := -O2 -Wall -Wextra $(MACHDEP) -D__WIIU__ -D__WUT__ \
	-I$(DEVKITPRO)/portlibs/wiiu/include -I$(DEVKITPRO)/portlibs/wiiu/include/SDL2 \
	-I$(DEVKITPRO)/wut/include
LDFLAGS := $(ARCH) $(RPXSPECS) -Wl,--section-ordering-file=$(CURDIR)/../../crt-order.ld -L$(DEVKITPRO)/portlibs/wiiu/lib -L$(DEVKITPRO)/wut/lib
WUHB_OPTIONS := --name="SDL2 Sample" --short-name="SDL2 Sample"
LIBS := -lSDL2main -lSDL2 -lm -lwut

all: $(TARGET).wuhb

$(TARGET).elf: main.c
	$(CC) $(CFLAGS) main.c $(LDFLAGS) $(LIBS) -o $@

clean:
	rm -f $(TARGET).elf $(TARGET).rpx $(TARGET).wuhb

.PRECIOUS: %.rpx
.PHONY: all clean
