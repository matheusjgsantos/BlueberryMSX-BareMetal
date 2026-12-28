#
# Makefile
#
# BlueberryMSX - Bare metal MSX emulator for Raspberry Pi (Circle)
# Target: Raspberry Pi 3, 32-bit ARM (Cortex-A53)
#
# Booted directly from the boot stick via kernel=msx.img (entry point 0x8000).
# Boots C-BIOS (MSX1) and renders the VDP to the framebuffer.
#

TARGET	= msx
RASPPI	= 3
AARCH	= 32

# CM4S build variant: BCM2711 CPU with the DWC2 USB host controller.
ifeq ($(strip $(CM4S_DWHCI)),1)
CFLAGS	+= -DCM4S_DWHCI
endif

# Circle's 32-bit sysinit halts silently before main() if _end exceeds
# MEM_KERNEL_START + KERNEL_MAX_SIZE (0x8000 + 2 MiB). The raw .img excludes
# BSS, so its file size alone cannot detect an oversized kernel.
.PHONY: all check-kernel-size
all: check-kernel-size
check-kernel-size: $(TARGET).img
	@end_hex=$$($(PREFIX)nm $(TARGET).elf | awk '$$3 == "_end" { print $$1 }'); \
		limit=$$((0x8000 + 0x200000)); \
		if [ -z "$$end_hex" ] || [ $$((0x$${end_hex:-0})) -gt "$$limit" ]; then \
			echo "ERROR: Circle kernel _end=0x$$end_hex exceeds 0x208000"; \
			exit 1; \
		fi; \
		echo "  MEM   kernel _end=0x$$end_hex <= 0x208000"

CIRCLEHOME ?= ../../../BlueberryMSX/circle

# Diagnostic-only A/B: delay D0 CE completion using the BlueberryMSX HMMM
# timing table, while leaving the VRAM copy itself synchronous.
V9938_DIAGNOSTIC_TIMED_D0_CE ?= 0
ifeq ($(V9938_DIAGNOSTIC_TIMED_D0_CE),1)
V9938_DIAGNOSTIC_CFLAGS += -DV9938_DIAGNOSTIC_TIMED_D0_CE
endif

EXTRAINCLUDE	+= -I../../include \
			-I../core \
			-I../chips \
			-I../chips/z80 \
			-I../chips/vdp \
	-I../chips/sound

OBJS = main.o \
	kernel.o \
	msx_task.o \
	vdpblit.o \
	overlay.o \
	sound.o \
	apilog.o \
	syscalls.o \
	biosrom.o \
	msxdiag_roms.o \
	msx_core.o \
	msx_cpu.o \
	msx_mapper.o \
	msx_rtc.o \
	msx_disk.o \
	r800.o \
	tms9918.o \
	v9938.o \
	psg.o \
	sn76489.o \
	msxbus.o \
	msxconfig.o \
	control.o

LIBS = $(CIRCLEHOME)/addon/vc4/sound/libvchiqsound.a \
	$(CIRCLEHOME)/addon/vc4/vchiq/libvchiq.a \
	$(CIRCLEHOME)/addon/linux/liblinuxemu.a \
	$(CIRCLEHOME)/addon/SDCard/libsdcard.a \
	$(CIRCLEHOME)/lib/usb/gadget/libusbgadget.a \
	$(CIRCLEHOME)/lib/usb/libusb.a \
	$(CIRCLEHOME)/lib/input/libinput.a \
	$(CIRCLEHOME)/lib/fs/fat/libfatfs.a \
	$(CIRCLEHOME)/lib/fs/libfs.a \
	$(CIRCLEHOME)/lib/sched/libsched.a \
	$(CIRCLEHOME)/lib/sound/libsound.a \
	$(CIRCLEHOME)/lib/libcircle.a

# toolchain newlib (printf, malloc via _sbrk, ...) - recipe-only, like LIBGCC.
# Must select the hard-float multilib to match our objects (-mfloat-abi=hard).
EXTRALIBS += "$(shell $(CC) -mcpu=cortex-a53 -mfloat-abi=hard -mfpu=neon-fp-armv8 -print-file-name=libc.a)"

# Header dependency tracking (-MMD): editing kernel.h must rebuild every TU
# that includes it; without this, stale objects with old CKernel layouts link.
CFLAGS += -MMD -MP

include $(CIRCLEHOME)/sample/Rules.mk

-include $(OBJS:.o=.d)

# Compile the MSX core C sources with Circle's ARM toolchain into local
# objects (the .o files in the source tree are host-build artifacts).
msx_core.o: ../core/msx.c
	@echo "  CC    $@"
	@$(CC) $(CFLAGS) $(C_STANDARD) -c -o $@ $<

msx_cpu.o: ../core/msx_cpu.c
	@echo "  CC    $@"
	@$(CC) $(CFLAGS) $(C_STANDARD) -c -o $@ $<

msx_mapper.o: ../core/msx_mapper.c
	@echo "  CC    $@"
	@$(CC) $(CFLAGS) $(C_STANDARD) -c -o $@ $<

msx_rtc.o: ../core/msx_rtc.c
	@echo "  CC    $@"
	@$(CC) $(CFLAGS) $(C_STANDARD) -c -o $@ $<

msx_disk.o: ../core/msx_disk.c
	@echo "  CC    $@"
	@$(CC) $(CFLAGS) $(C_STANDARD) -c -o $@ $<

r800.o: ../chips/z80/R800.c
	@echo "  CC    $@"
	@$(CC) $(CFLAGS) $(C_STANDARD) -c -o $@ $<

tms9918.o: ../chips/vdp/tms9918.c
	@echo "  CC    $@"
	@$(CC) $(CFLAGS) $(C_STANDARD) -c -o $@ $<

v9938.o: ../chips/vdp/v9938.c
	@echo "  CC    $@"
	@$(CC) $(CFLAGS) $(C_STANDARD) $(V9938_DIAGNOSTIC_CFLAGS) -c -o $@ $<

psg.o: ../chips/sound/psg.c
	@echo "  CC    $@"
	@$(CC) $(CFLAGS) $(C_STANDARD) -c -o $@ $<

sn76489.o: ../chips/sound/sn76489.c
	@echo "  CC    $@"
	@$(CC) $(CFLAGS) $(C_STANDARD) -c -o $@ $<
