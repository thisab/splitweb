# Mask rendering benchmark (study 3.4a): experimental, not part of the client.
#
#   make            ../../out/maskbench/MASKBENCH.EXE, MASKB24.EXE and SYSINFO.EXE (OpenWatcom v2: WATCOM must
#                   point to the install and its binl64 directory be on PATH)
#   make hosttest   host build of the composition core and its check against the
#                   Python reference (needs the extractor's MASKS.PAK)
#   make check      imports (Windows 95 list) and instructions (486 + 387) of the exe
#
# Same flags as the client: -4r 486 instruction set, -fpc no inline x87.

O       = ../../out/maskbench
PYTHON ?= ../../../.venv/bin/python
HOSTCC ?= cc
APPFL   = -q -bt=nt -4r -fpc -ox -wx -we -I.
OWINC   = INCLUDE=$(WATCOM)/h:$(WATCOM)/h/nt

.PHONY: all hosttest check

all: $(O)/MASKBENCH.EXE $(O)/SYSINFO.EXE $(O)/MASKB24.EXE

$(O)/SYSINFO.EXE: sysinfo.c
	mkdir -p $(O)/obj
	$(OWINC) wcc386 $(APPFL) -fo=$(O)/obj/sysinfo.obj sysinfo.c
	cd $(O)/obj && wlink option quiet system nt name ../SYSINFO.EXE file sysinfo.obj

$(O)/MASKBENCH.EXE: maskbench.c maskcore.c maskcore.h
	mkdir -p $(O)/obj
	$(OWINC) wcc386 $(APPFL) -fo=$(O)/obj/maskcore.obj maskcore.c
	$(OWINC) wcc386 $(APPFL) -fo=$(O)/obj/maskbench.obj maskbench.c
	cd $(O)/obj && wlink option quiet system win95 name ../MASKBENCH.EXE file { maskcore.obj maskbench.obj }

$(O)/MASKB24.EXE: maskb24.c maskcore.c maskcore.h
	mkdir -p $(O)/obj
	$(OWINC) wcc386 $(APPFL) -fo=$(O)/obj/maskcore.obj maskcore.c
	$(OWINC) wcc386 $(APPFL) -fo=$(O)/obj/maskb24.obj maskb24.c
	cd $(O)/obj && wlink option quiet system win95 name ../MASKB24.EXE file { maskcore.obj maskb24.obj }

hosttest: maskcore.c maskcore.h hosttest.c
	mkdir -p $(O)
	$(HOSTCC) -std=c89 -pedantic -Wall -Wextra -Werror -O2 -o $(O)/hosttest hosttest.c maskcore.c
	$(O)/hosttest $(O)
	$(PYTHON) check_host.py $(O)

check: all
	$(PYTHON) check_exe.py $(O)/MASKBENCH.EXE
	$(PYTHON) check_exe.py $(O)/SYSINFO.EXE
	$(PYTHON) check_exe.py $(O)/MASKB24.EXE
