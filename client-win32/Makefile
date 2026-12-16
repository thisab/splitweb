# Splitweb Win32 client (milestone 2.5c): OpenWatcom v2 cross-build.
#
#   make            build/turbo-mmx/SPLITWEB.EXE with the default JPEG=turbo-mmx
#                   (JPEG=ijg: build/SPLITWEB.EXE; JPEG=turbo: build/turbo/;
#                   ../third_party/codecs.mk). WATCOM must point to the install,
#                   and its binl64 directory be on PATH; turbo-mmx needs NASM 3.02
#   make fixtures   generate the local test fixtures and scripts (Python,
#                   protocol 0.4)
#   make fixtures-net
#                   the network-mode files for the server at SW_SERVER
#                   (default 127.0.0.1; given on the command line, never
#                   stored); protocol 0.4 (C2g g4)
#   make netcheck   host replay of the network scripts (tests/replay_net.py):
#                   their commands, and their navigation against the
#                   synthetic server on 127.0.0.1:SW_REPLAY_PORT (default
#                   8096) with each client profile's HELLO; the client
#                   itself is not run
#   make fixturecheck
#                   the fixtures through libsplitweb with the client's
#                   fixture-mode parameters for 8, 16 and 64 MiB machines
#                   (test_fixtures: budget accounts, allocator limit, release)
#   make package    build/pkg: the program, its INI, fixtures and scripts (developer use)
#   make release    build/release: a release-candidate package with every licence and
#                   notice file, checked from the produced zip (docs/RELEASING.md 4, D-157);
#                   never published by the build
#   make netia      the client's portable core as a TCP client of the browsing
#                   server with local pages: interaction scenarios (D-196);
#                   needs Chromium, run inside a memory scope
#   make check      import and instruction checks of the executable, and the
#                   host tests of the download file-name rules, the
#                   connection settings checks and the 8-bit palette module
#                   against a palette display mock, and of the coverage masks:
#                   the portable composition, and the renderer against a GDI
#                   mock and reference pixels from refclient, the software
#                   stretch into strips (D-167), and the interaction state
#                   against a 0.5 stream from the reference encoder (test_ia,
#                   D-196), and the scroll-span planning against a row-by-row
#                   simulation of the window (test_scrspan) (hosttest)
#   make clean
#
# The library is compiled with its own strict flags (-za); the backend needs
# the OpenWatcom extensions of windows.h. -4r: 486 instruction set; -fpc: no
# inline x87: any floating point becomes OpenWatcom run-time calls. Project-owned code uses
# none; the vendored libjpeg float IDCT is linked but not selected
# (docs/d/D-UPSTREAM-REUSE.md section 5). The library is the active
# protocol 0.5 one (D9); the vendored zlib and libjpeg decoder subsets are
# compiled unchanged with the library's codec flags (D-133).

LIBDIR  = ../libsplitweb
include ../third_party/codecs.mk
B      ?= build
ifneq ($(JPEG),ijg)
override B := $(B)/$(JPEG)
endif
TPOBJ   = $(notdir $(CODECSRC:.c=.obj))
HOSTTPOBJ := $(TPOBJ)
TPOBJ  += $(JPEG_MMX_OBJ)
CODEC   = -dNO_GZIP -dZ_SOLO -dz_off_t=long -I$(TP)/zlib $(JPEG_INC) $(JPEG_DEF)
PYTHON ?= python3
SW_SERVER ?= 127.0.0.1
SW_REPLAY_PORT ?= 8096
LIBSRC  = sw_decode sw_tlv sw_util sw_doc sw_session sw_render sw_encode sw_image sw_codec sw_pal8_lut sw_pal8_inverse sw_inflate \
          sw_jpeg sw_jmem sw_store sw_jsimd sw_cpu
APPSRC  = main doc view draw test perf net dl dlwin dlname settings cfgcheck uitext pal palcore mask maskpx tmask \
          imgmem caps prepass memctrl memadv mpguard rxloop netid sstretch addrsel ia interact scrspan
HOSTCC ?= cc
# the palette host tests run with the sanitizers where the host compiler has them
SANFL  ?= -g -fsanitize=address,undefined
LIBFL   = -q -bt=nt -4r -fpc -ox -za -wx -we -I$(LIBDIR)/include $(CODEC)
TPFL    = -q -bt=nt -4r -fpc -ox -za -fr $(CODEC)
APPFL   = -q -bt=nt -4r -fpc -ox -wx -we -I$(LIBDIR)/include -Isrc $(JPEG_DEF)
OWINC   = INCLUDE=$(WATCOM)/h:$(WATCOM)/h/nt

.PHONY: all fixtures fixtures-net netcheck netia fixturecheck package release check hosttest clean

all: $(B)/SPLITWEB.EXE

$(B)/SPLITWEB.EXE: $(addprefix src/,$(addsuffix .c,$(APPSRC))) src/sw_win.h src/dlname.h src/cfgcheck.h src/uitext.h src/pal.h src/palcore.h \
                   src/imgmem.h src/caps.h src/prepass.h src/memctrl.h src/memadv.h src/mpguard.h src/rxloop.h src/netid.h src/sstretch.h src/addrsel.h src/ia.h src/scrspan.h $(addprefix $(LIBDIR)/src/,$(addsuffix .c,$(LIBSRC))) \
                   $(LIBDIR)/include/splitweb.h $(LIBDIR)/src/sw_codec.h $(LIBDIR)/src/sw_pal8_inverse.h $(CODEC_INPUTS) Makefile
	mkdir -p $(B)/obj
	for f in $(CODECSRC); do \
	    $(OWINC) wcc386 $(TPFL) -fo=$(B)/obj/$$(basename $$f .c).obj $$f || exit 1; \
	done
	$(if $(JPEG_MMX_OBJ),$(call nasm_mmx,$(B)/obj))
	$(if $(JPEG_MMX_OBJ),$(PYTHON) tests/audit_mmx.py $(addprefix $(B)/obj/,$(JPEG_MMX_OBJ)))
	for f in $(LIBSRC); do \
	    $(OWINC) wcc386 $(LIBFL) -fo=$(B)/obj/$$f.obj $(LIBDIR)/src/$$f.c || exit 1; \
	done
	for f in $(APPSRC); do \
	    $(OWINC) wcc386 $(APPFL) -fo=$(B)/obj/$$f.obj src/$$f.c || exit 1; \
	done
	cd $(B)/obj && wlink option quiet system win95 option verbose option map=../splitweb.map \
	    name ../SPLITWEB.EXE file { $(TPOBJ) $(addsuffix .obj,$(LIBSRC) $(APPSRC)) }

fixtures:
	mkdir -p $(B)/fix
	$(PYTHON) tests/gen_scenes.py $(B)/fix

fixtures-net: fixtures
	$(PYTHON) tests/gen_net.py $(B)/fix --server $(SW_SERVER)

netcheck: hosttest
	mkdir -p $(B)/netcheck
	$(PYTHON) tests/gen_net.py $(B)/netcheck --server 127.0.0.1 --port $(SW_REPLAY_PORT)
	$(PYTHON) tests/replay_net.py $(B)/netcheck $(B)/hello_dump --port $(SW_REPLAY_PORT)

fixturecheck: $(B)/host/tp.a fixtures
	$(HOSTCC) -std=c89 -pedantic -Wall -Wextra -Werror $(SANFL) -Isrc -I$(LIBDIR)/include -I$(LIBDIR)/src $(HOSTDEF) \
	    -o $(B)/test_fixtures src/prepass.c src/caps.c src/imgmem.c src/palcore.c $(HOSTLIB) \
	    tests/test_fixtures.c $(B)/host/tp.a
	cd $(B)/fix && ../test_fixtures . *.BIN > ../test_fixtures.log || { cat ../test_fixtures.log; exit 1; }
	tail -1 $(B)/test_fixtures.log

package: all fixtures
	rm -rf $(B)/pkg
	mkdir -p $(B)/pkg
	cp $(B)/SPLITWEB.EXE $(B)/fix/* $(B)/pkg/
	$(call jpeg_notices,$(B)/pkg)
	cd $(B)/pkg && sha256sum * > ../SHA256.TXT

# A release candidate: the executable's notices (check_exe.py), the package assembled from the
# link map's components (release/mkpkg.py) and checked from the zip, defective copies included
# (tests/check_package.py). Never written into build/manual-net; nothing is published.
release: all
	$(PYTHON) tests/check_exe.py $(B)/SPLITWEB.EXE --map $(B)/splitweb.map --jpeg $(JPEG)
	$(PYTHON) release/mkpkg.py --exe $(B)/SPLITWEB.EXE --map $(B)/splitweb.map --jpeg $(JPEG) \
	    --owpl $(WATCOM)/license.txt --banner "$$(wcc386 -? 2>&1 | head -2 | tr '\n' ' ')" \
	    --out $(B)/release > $(B)/release.out
	head -1 $(B)/release.out
	$(PYTHON) tests/check_package.py "$$(tail -1 $(B)/release.out)" --exe $(B)/SPLITWEB.EXE \
	    --map $(B)/splitweb.map --jpeg $(JPEG) --owpl $(WATCOM)/license.txt --selftest

# The network receive slice against a model of Windows Sockets 1.1 notification (D7 E1), on the fixture streams.
rxcheck: $(B)/host/tp.a fixtures
	$(HOSTCC) -std=c89 -pedantic -Wall -Wextra -Werror $(SANFL) -Isrc -I$(LIBDIR)/include -I$(LIBDIR)/src $(HOSTDEF) \
	    -o $(B)/test_rxloop src/rxloop.c src/netid.c src/caps.c src/imgmem.c src/palcore.c $(HOSTLIB) tests/test_rxloop.c $(B)/host/tp.a
	cd $(B)/fix && ../test_rxloop . S01.BIN S02.BIN S06.BIN S10.BIN S11.BIN > ../test_rxloop.log || { cat ../test_rxloop.log; exit 1; }
	cat $(B)/test_rxloop.log

check: all hosttest rxcheck
	$(PYTHON) tests/test_isa486.py
	$(PYTHON) tests/check_exe.py $(B)/SPLITWEB.EXE --map $(B)/splitweb.map --jpeg $(JPEG)

# The library and the vendored codec subsets for the host tests that run
# sessions (the vendored files with their own warnings, as in libsplitweb).
HOSTLIB = $(addprefix $(LIBDIR)/src/,$(addsuffix .c,$(LIBSRC)))
HOSTDEF = -DNO_GZIP -DZ_SOLO -Dz_off_t=long -I$(TP)/zlib $(JPEG_INC) $(JPEG_DEF)
HOST_TP_SANFL ?= $(SANFL)

$(B)/host/tp.a: $(CODEC_INPUTS) Makefile
	mkdir -p $(B)/host
	for f in $(CODECSRC); do \
	    $(HOSTCC) -std=c89 -O1 $(HOST_TP_SANFL) $(HOSTDEF) -c -o $(B)/host/$$(basename $$f .c).o $$f || exit 1; \
	done
	rm -f $@.tmp
	ar rcs $@.tmp $(addprefix $(B)/host/,$(HOSTTPOBJ:.obj=.o))
	mv $@.tmp $@

hosttest: $(B)/host/tp.a
	mkdir -p $(B)
	$(HOSTCC) -std=c89 -pedantic -Wall -Wextra -Werror $(SANFL) -Isrc -I$(LIBDIR)/include -I$(LIBDIR)/src $(HOSTDEF) \
	    -o $(B)/test_caps src/caps.c src/imgmem.c src/palcore.c $(HOSTLIB) tests/test_caps.c $(B)/host/tp.a
	$(B)/test_caps
	$(HOSTCC) -std=c89 -pedantic -Wall -Wextra -Werror $(SANFL) -Isrc -I$(LIBDIR)/include -I$(LIBDIR)/src $(HOSTDEF) \
	    -o $(B)/test_memctrl src/memctrl.c src/caps.c src/imgmem.c src/palcore.c $(HOSTLIB) tests/test_memctrl.c $(B)/host/tp.a
	$(B)/test_memctrl
	$(HOSTCC) -std=c89 -pedantic -Wall -Wextra -Werror $(SANFL) -Isrc -I$(LIBDIR)/include -I$(LIBDIR)/src $(HOSTDEF) \
	    -o $(B)/test_prepass src/prepass.c src/caps.c src/imgmem.c $(HOSTLIB) tests/test_prepass.c $(B)/host/tp.a
	$(B)/test_prepass
	$(HOSTCC) -std=c89 -pedantic -Wall -Wextra -Werror $(SANFL) -Isrc -I$(LIBDIR)/include -I$(LIBDIR)/src $(HOSTDEF) \
	    -o $(B)/hello_dump src/caps.c src/palcore.c src/ia.c $(HOSTLIB) tests/hello_dump.c $(B)/host/tp.a
	$(PYTHON) tests/check_hello.py $(B)/hello_dump $(B)/hello
	$(HOSTCC) -std=c89 -pedantic -Wall -Wextra -Werror $(SANFL) -Isrc -I$(LIBDIR)/include \
	    -o $(B)/test_imgmem src/imgmem.c tests/test_imgmem.c
	$(B)/test_imgmem
	$(HOSTCC) -std=c89 -pedantic -Wall -Wextra -Werror -Isrc -o $(B)/test_dlname src/dlname.c tests/test_dlname.c
	$(B)/test_dlname
	$(HOSTCC) -std=c89 -pedantic -Wall -Wextra -Werror -Isrc -o $(B)/test_cfgcheck src/cfgcheck.c tests/test_cfgcheck.c
	$(B)/test_cfgcheck
	$(HOSTCC) -std=c89 -pedantic -Wall -Wextra -Werror $(SANFL) -Isrc -I$(LIBDIR)/include -o $(B)/test_uitext src/uitext.c tests/test_uitext.c
	$(B)/test_uitext
	$(HOSTCC) -std=c89 -pedantic -Wall -Wextra -Werror $(SANFL) -Isrc -o $(B)/test_palcore src/palcore.c tests/test_palcore.c
	$(B)/test_palcore
	$(HOSTCC) -std=c89 -pedantic -Wall -Wextra -Werror $(SANFL) -Itests/palmock -Isrc -o $(B)/test_pal \
	    src/pal.c src/palcore.c tests/palmock/palmock.c tests/test_pal.c
	$(B)/test_pal > $(B)/test_pal.log || { cat $(B)/test_pal.log; exit 1; }
	tail -1 $(B)/test_pal.log
	$(HOSTCC) -std=c89 -pedantic -Wall -Wextra -Werror $(SANFL) -Isrc -I$(LIBDIR)/include -I$(LIBDIR)/src \
	    -o $(B)/test_maskpx src/maskpx.c $(LIBDIR)/src/sw_util.c tests/test_maskpx.c -lm
	$(B)/test_maskpx
	$(PYTHON) tests/gen_maskref.py $(B)/maskref.h
	$(HOSTCC) -std=c89 -pedantic -Wall -Wextra -Werror $(SANFL) -Itests/maskmock -Isrc -I$(B) \
	    -I$(LIBDIR)/include -I$(LIBDIR)/src -o $(B)/test_mask src/mask.c src/maskpx.c \
	    tests/maskmock/maskmock.c $(LIBDIR)/src/sw_util.c tests/test_mask.c
	$(B)/test_mask
	$(HOSTCC) -std=c89 -pedantic -Wall -Wextra -Werror $(SANFL) -Isrc -I$(LIBDIR)/include \
	    -o $(B)/test_sstretch src/sstretch.c tests/test_sstretch.c
	$(B)/test_sstretch
	$(HOSTCC) -std=c89 -pedantic -Wall -Wextra -Werror $(SANFL) -Isrc -I$(LIBDIR)/include \
	    -o $(B)/test_mpguard src/mpguard.c tests/test_mpguard.c
	$(B)/test_mpguard
	$(HOSTCC) -std=c89 -pedantic -Wall -Wextra -Werror $(SANFL) -Isrc -o $(B)/test_addrsel src/addrsel.c tests/test_addrsel.c
	$(B)/test_addrsel
	$(PYTHON) tests/gen_ia.py $(B)/ia.bin
	$(HOSTCC) -std=c89 -pedantic -Wall -Wextra -Werror $(SANFL) -Isrc -I$(LIBDIR)/include -I$(LIBDIR)/src $(HOSTDEF) \
	    -o $(B)/test_ia src/ia.c $(HOSTLIB) tests/test_ia.c $(B)/host/tp.a
	$(B)/test_ia $(B)/ia.bin
	$(HOSTCC) -std=c89 -pedantic -Wall -Wextra -Werror $(SANFL) -Isrc -I$(LIBDIR)/include \
	    -I$(LIBDIR)/src -o $(B)/test_scrspan src/scrspan.c $(LIBDIR)/src/sw_render.c $(LIBDIR)/src/sw_doc.c $(LIBDIR)/src/sw_util.c tests/test_scrspan.c
	$(B)/test_scrspan

# The client's portable core (caps.c, libsplitweb, ia.c) as a TCP client of server/browse.py
# with the local test pages (D9, D-196): interaction scenarios and the server's log hygiene.
# Needs Chromium; not part of check. Run it inside a memory scope (AGENTS.md, host safety).
netia: $(B)/host/tp.a
	$(HOSTCC) -std=c89 -pedantic -Wall -Wextra -Werror $(SANFL) -Isrc -I$(LIBDIR)/include -I$(LIBDIR)/src $(HOSTDEF) \
	    -o $(B)/net_ia src/ia.c src/caps.c src/imgmem.c src/palcore.c $(HOSTLIB) tests/net_ia.c $(B)/host/tp.a
	$(PYTHON) tests/run_net_ia.py $(B)/net_ia $(B)/netia

# The Windows 9x memory diagnostic (diag/memdiag.c, docs/d/D5-WIN9X-MEMORY.md): independent of
# the client and the library; Windows 95 imports and the 486/387 baseline are checked.
memdiag: $(B)/MEMDIAG.EXE
$(B)/MEMDIAG.EXE: diag/memdiag.c tests/check_diag.py
	mkdir -p $(B)/diag
	INCLUDE=$(WATCOM)/h:$(WATCOM)/h/nt wcc386 -q -bt=nt -4r -fpc -ox -wx -we -fo=$(B)/diag/memdiag.obj diag/memdiag.c
	cd $(B)/diag && wlink option quiet system win95 option verbose option map=memdiag.map name MEMDIAG.EXE file { memdiag.obj }
	$(PYTHON) tests/check_diag.py $(B)/diag/MEMDIAG.EXE $(B)/diag/memdiag.map
	cp $(B)/diag/MEMDIAG.EXE $@

clean:
	rm -rf $(B)
