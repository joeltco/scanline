# Builds app_booter.bin (Dimok/Segher, GPLv2) - copies a DOL/ELF from APP_BASE into place and jumps.
CC := $(DEVKITPPC)/bin/powerpc-eabi-gcc
OBJCOPY := $(DEVKITPPC)/bin/powerpc-eabi-objcopy
CFLAGS := -DHW_RVL -DGEKKO -Wall -O1 -ffreestanding -std=gnu99 -mno-eabi -mno-sdata -mcpu=750 -I$(DEVKITPRO)/libogc/include
LDFLAGS := -nostartfiles -nostdlib -mno-eabi -mno-sdata -mcpu=750 -Wl,--no-warn-rwx-segments
OBJS := crt0.o main.o dolloader.o elfloader.o string.o sync.o
app_booter.bin: app_booter.elf
	$(OBJCOPY) -O binary $< $@
app_booter.elf: link.ld $(OBJS)
	$(CC) -n -T link.ld $(OBJS) $(LDFLAGS) -o $@
%.o: %.c
	$(CC) $(CFLAGS) -c $< -o $@
%.o: %.s
	$(CC) $(CFLAGS) -c $< -o $@
clean:
	rm -f *.o *.elf *.bin
return.elf: return.ld return.o dolloader.o string.o sync.o
	$(CC) -n -T return.ld $(filter %.o,$^) $(LDFLAGS) -o $@
return.bin: return.elf
	$(OBJCOPY) -O binary $< $@
crt0.o: return.bin
