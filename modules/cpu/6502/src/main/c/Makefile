# Builds BDOS (the ROM) and every "app" (.c file meant to be loaded as a
# regular file and run - CCP.COM today, whatever else later) with cl65.
#
# BDOS gets its own rule: a different linker config (bdos.cfg, ROM-origin
# $A000 rather than RAM-origin $0300) and a different set of files to link
# (bdos_jumptable.s instead of a generic app's own code calling through
# bdos_glue.s). It's also the one binary Java actually loads directly
# (AbstractMemoryLayer.loadBinary() - see bdos.cfg's comment for why this
# needs a raw-binary load rather than the Intel-hex path BIOS.hex/
# MONITOR.hex use), so "install" copies it into the resource directories
# the same way the asm Makefile already does for those two.
#
# Every app links against bios_glue.s, bdos_glue.s, and bios_util.c
# unconditionally, even one like hello.c that doesn't call everything there -
# cl65 includes an explicitly listed input file's code wholesale, unlike
# library linking, so this costs a handful of unused bytes per app in
# exchange for one simple rule instead of a per-app list of which files it
# happens to need.
#
# Apps aren't installed anywhere by this Makefile - unlike BDOS, they're
# not loaded by Java at all. They become CCP.COM (or whatever) by hand, via
# CpmDiskTool's "put" subcommand onto a disk image:
#   mvn -pl modules/Disk exec:java -Dexec.mainClass=com.mj.Disk.CpmDiskTool \
#       -Dexec.args="put disk0.img ccp.bin CCP.COM"
#
# bios.h/bdos.h and hello.c/bdos.c/ccp.c/bios_util.c/graphics.c/edit.c all
# now live in ../../../c-shared - shared unchanged with the Z80/SDCC side,
# see those headers' own comments - so CFLAGS needs an explicit -I to find
# them, and every one of those .c files needs its own explicit rule
# referencing $(CSHARED) (the generic %.bin pattern below no longer
# matches anything, since every app has moved - kept as a fallback for a
# future app that stays 6502-only).

CC65 = cl65
CSHARED = ../../../../c-shared
CFLAGS = -O -t none -I$(CSHARED)

APPS = hello ccp edit graphics rtest

.PHONY: all install clean

all: bdos.bin $(patsubst %,%.bin,$(APPS))

bdos.bin: $(CSHARED)/bdos.c bdos_jumptable.s bios_glue.s bdos.cfg $(CSHARED)/bios.h
	$(CC65) $(CFLAGS) -C bdos.cfg -m bdos.map -o bdos.bin $(CSHARED)/bdos.c bdos_jumptable.s bios_glue.s

hello.bin: $(CSHARED)/hello.c bios_glue.s bdos_glue.s $(CSHARED)/bios_util.c simplecpu.cfg $(CSHARED)/bios.h $(CSHARED)/bdos.h
	$(CC65) $(CFLAGS) -C simplecpu.cfg -m hello.map -o hello.bin $(CSHARED)/hello.c bios_glue.s bdos_glue.s $(CSHARED)/bios_util.c

ccp.bin: $(CSHARED)/ccp.c bios_glue.s bdos_glue.s $(CSHARED)/bios_util.c simplecpu.cfg $(CSHARED)/bios.h $(CSHARED)/bdos.h
	$(CC65) $(CFLAGS) -C simplecpu.cfg -m ccp.map -o ccp.bin $(CSHARED)/ccp.c bios_glue.s bdos_glue.s $(CSHARED)/bios_util.c

graphics.bin: $(CSHARED)/graphics.c bios_glue.s bdos_glue.s $(CSHARED)/bios_util.c simplecpu.cfg $(CSHARED)/bios.h $(CSHARED)/bdos.h
	$(CC65) $(CFLAGS) -C simplecpu.cfg -m graphics.map -o graphics.bin $(CSHARED)/graphics.c bios_glue.s bdos_glue.s $(CSHARED)/bios_util.c

edit.bin: $(CSHARED)/edit.c bios_glue.s bdos_glue.s $(CSHARED)/bios_util.c simplecpu.cfg $(CSHARED)/bios.h $(CSHARED)/bdos.h
	$(CC65) $(CFLAGS) -C simplecpu.cfg -m edit.map -o edit.bin $(CSHARED)/edit.c bios_glue.s bdos_glue.s $(CSHARED)/bios_util.c

rtest.bin: $(CSHARED)/rtest.c $(CSHARED)/blockio.c $(CSHARED)/blockio.h bios_glue.s bdos_glue.s $(CSHARED)/bios_util.c simplecpu.cfg $(CSHARED)/bios.h $(CSHARED)/bdos.h
	$(CC65) $(CFLAGS) -C simplecpu.cfg -m rtest.map -o rtest.bin $(CSHARED)/rtest.c $(CSHARED)/blockio.c bios_glue.s bdos_glue.s $(CSHARED)/bios_util.c

%.bin: %.c bios_glue.s bdos_glue.s $(CSHARED)/bios_util.c simplecpu.cfg $(CSHARED)/bios.h $(CSHARED)/bdos.h
	$(CC65) $(CFLAGS) -C simplecpu.cfg -m $*.map -o $@ $< bios_glue.s bdos_glue.s $(CSHARED)/bios_util.c

install: bdos.bin
	cp bdos.bin ../../main/resources
	cp bdos.bin ../../test/resources

clean:
	rm -f *.bin *.map
