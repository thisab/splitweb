# Mask rendering benchmark (study 3.4a): experimental, not part of the client.
#
#   make            ../../out/maskbench/MASKBENCH.EXE, MASKB24.EXE, MASKDEP.EXE and SYSINFO.EXE (OpenWatcom v2: WATCOM must
#                   point to the install and its binl64 directory be on PATH)
#   make hosttest   host build of the composition core and its check against the
#                   Python reference (needs the extractor's MASKS.PAK)
#   make mocktest   MASKDEP.EXE's logic on the host against a GDI mock, every display mode
#   make check      imports (Windows 95 list) and instructions (486 + 387) of the exe
#
# Same flags as the client: -4r 486 instruction set, -fpc no inline x87.

O       = ../../out/maskbench
PYTHON ?= ../../../.venv/bin/python
HOSTCC ?= cc
APPFL   = -q -bt=nt -4r -fpc -ox -wx -we -I.
OWINC   = INCLUDE=$(WATCOM)/h:$(WATCOM)/h/nt

.PHONY: all hosttest mocktest check

all: $(O)/MASKBENCH.EXE $(O)/SYSINFO.EXE $(O)/MASKB24.EXE $(O)/MASKDEP.EXE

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

$(O)/MASKDEP.EXE: maskdepth.c maskcore.c maskcore.h
	mkdir -p $(O)/obj
	$(OWINC) wcc386 $(APPFL) -fo=$(O)/obj/maskcore.obj maskcore.c
	$(OWINC) wcc386 $(APPFL) -fo=$(O)/obj/maskdepth.obj maskdepth.c
	cd $(O)/obj && wlink option quiet system win95 name ../MASKDEP.EXE file { maskcore.obj maskdepth.obj }

hosttest: maskcore.c maskcore.h hosttest.c
	mkdir -p $(O)
	$(HOSTCC) -std=c89 -pedantic -Wall -Wextra -Werror -O2 -o $(O)/hosttest hosttest.c maskcore.c
	$(O)/hosttest $(O)
	$(PYTHON) check_host.py $(O)

# MASKDEP.EXE's logic on the host, against a mock of the GDI (mock/): every display mode,
# with the address and undefined-behaviour sanitizers
MOCKMODES ?= 16 15 24 32 8
mocktest: maskdepth.c maskcore.c maskcore.h mock/windows.h mock/mockgdi.c
	mkdir -p $(O)
	$(HOSTCC) -std=c89 -Wall -Wextra -Werror -O1 -g -fsanitize=address,undefined -Imock \
		-o $(O)/maskdep_mock maskdepth.c maskcore.c mock/mockgdi.c
	for m in $(MOCKMODES); do \
		mkdir -p $(O)/mock$$m && cp $(O)/MASKS.PAK $(O)/mock$$m/ && \
		(cd $(O)/mock$$m && MOCK_BPP=$$m ../maskdep_mock > run.log 2>&1); \
		grep -q "^exit 0" $(O)/mock$$m/MASKDEP.TXT && ! grep -q truncated $(O)/mock$$m/MASKDEP.TXT \
			&& echo "mock $$m bits: ok" || { echo "mock $$m bits: FAILED"; exit 1; }; \
	done
	# negative test: a mock that corrupts one pixel per copy must be caught (exit 2)
	$(HOSTCC) -std=c89 -Wall -Wextra -Werror -O1 -g -DMOCK_BREAK -Imock \
		-o $(O)/maskdep_mockbad maskdepth.c maskcore.c mock/mockgdi.c
	mkdir -p $(O)/mockbad && cp $(O)/MASKS.PAK $(O)/mockbad/
	cd $(O)/mockbad && MOCK_BPP=16 ../maskdep_mockbad > run.log 2>&1; \
		grep -q "^exit 2" MASKDEP.TXT && echo "negative test: failures detected, ok" \
		|| { echo "negative test: NOT detected"; exit 1; }

check: all
	$(PYTHON) check_exe.py $(O)/MASKBENCH.EXE
	$(PYTHON) check_exe.py $(O)/SYSINFO.EXE
	$(PYTHON) check_exe.py $(O)/MASKB24.EXE
	$(PYTHON) check_exe.py $(O)/MASKDEP.EXE
