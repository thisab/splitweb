# Splitweb Win32 client (milestone 2.5c): OpenWatcom v2 cross-build.
#
#   make            build/SPLITWEB.EXE (WATCOM must point to the install,
#                   and its binl64 directory be on PATH)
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
#   make package    build/pkg: the program, its INI, fixtures and scripts
#   make check      import and instruction checks of the executable, and the
#                   host tests of the download file-name rules, the
#                   connection settings checks and the 8-bit palette module
#                   against a palette display mock, and of the coverage masks:
#                   the portable composition, and the renderer against a GDI
#                   mock and reference pixels from refclient (hosttest)
#   make clean
#
# The library is compiled with its own strict flags (-za); the backend needs
# the OpenWatcom extensions of windows.h. -4r: 486 instruction set; -fpc: no
# inline x87: any floating point becomes OpenWatcom run-time calls. Project-owned code uses
# none; the vendored libjpeg float IDCT is linked but not selected
# (docs/d/D-UPSTREAM-REUSE.md section 5). The library is the active
# protocol 0.4 one (C2f); the vendored zlib and libjpeg decoder subsets are
# compiled unchanged with the library's codec flags (D-133).

LIBDIR  = ../libsplitweb
TP      = ../third_party
ZSRC    = inflate inftrees inffast adler32 zutil
JSRC    = jdapimin jdapistd jdarith jdinput jdmarker jdmaster jdhuff jdmainct jdcoefct jdpostct \
          jddctmgr jidctfst jidctflt jidctint jdsample jdcolor jquant1 jquant2 jdmerge jaricom \
          jcomapi jutils jmemmgr
CODEC   = -dNO_GZIP -dZ_SOLO -dz_off_t=long -I$(TP)/zlib -I$(TP)/libjpeg
B       = build
PYTHON ?= python3
SW_SERVER ?= 127.0.0.1
SW_REPLAY_PORT ?= 8096
LIBSRC  = sw_decode sw_tlv sw_util sw_doc sw_session sw_render sw_encode sw_image sw_codec sw_pal8_lut sw_inflate \
          sw_jpeg sw_jmem sw_store
APPSRC  = main doc view draw test perf net dl dlwin dlname settings cfgcheck uitext pal palcore mask maskpx tmask \
          imgmem caps prepass
HOSTCC ?= cc
# the palette host tests run with the sanitizers where the host compiler has them
SANFL  ?= -g -fsanitize=address,undefined
LIBFL   = -q -bt=nt -4r -fpc -ox -za -wx -we -I$(LIBDIR)/include $(CODEC)
TPFL    = -q -bt=nt -4r -fpc -ox -za -fr $(CODEC)
APPFL   = -q -bt=nt -4r -fpc -ox -wx -we -I$(LIBDIR)/include -Isrc
OWINC   = INCLUDE=$(WATCOM)/h:$(WATCOM)/h/nt

.PHONY: all fixtures fixtures-net netcheck fixturecheck package check hosttest clean

all: $(B)/SPLITWEB.EXE

$(B)/SPLITWEB.EXE: $(addprefix src/,$(addsuffix .c,$(APPSRC))) src/sw_win.h src/dlname.h src/cfgcheck.h src/uitext.h src/pal.h src/palcore.h \
                   src/imgmem.h src/caps.h src/prepass.h $(addprefix $(LIBDIR)/src/,$(addsuffix .c,$(LIBSRC))) $(LIBDIR)/include/splitweb.h Makefile
	mkdir -p $(B)/obj
	for f in $(ZSRC); do \
	    $(OWINC) wcc386 $(TPFL) -fo=$(B)/obj/$$f.obj $(TP)/zlib/$$f.c || exit 1; \
	done
	for f in $(JSRC); do \
	    $(OWINC) wcc386 $(TPFL) -fo=$(B)/obj/$$f.obj $(TP)/libjpeg/$$f.c || exit 1; \
	done
	for f in $(LIBSRC); do \
	    $(OWINC) wcc386 $(LIBFL) -fo=$(B)/obj/$$f.obj $(LIBDIR)/src/$$f.c || exit 1; \
	done
	for f in $(APPSRC); do \
	    $(OWINC) wcc386 $(APPFL) -fo=$(B)/obj/$$f.obj src/$$f.c || exit 1; \
	done
	cd $(B)/obj && wlink option quiet system win95 option verbose option map=../splitweb.map \
	    name ../SPLITWEB.EXE file { $(addsuffix .obj,$(ZSRC) $(JSRC) $(LIBSRC) $(APPSRC)) }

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
	cd $(B)/pkg && sha256sum * > ../SHA256.TXT

check: all hosttest
	$(PYTHON) tests/test_isa486.py
	$(PYTHON) tests/check_exe.py $(B)/SPLITWEB.EXE --map $(B)/splitweb.map

# The 0.4 library and the vendored codec subsets for the host tests that run
# sessions (the vendored files with their own warnings, as in libsplitweb).
HOSTLIB = $(addprefix $(LIBDIR)/src/,$(addsuffix .c,$(LIBSRC)))
HOSTTP  = $(addprefix $(TP)/zlib/,$(addsuffix .c,$(ZSRC))) $(addprefix $(TP)/libjpeg/,$(addsuffix .c,$(JSRC)))
HOSTDEF = -DNO_GZIP -DZ_SOLO -Dz_off_t=long -I$(TP)/zlib -I$(TP)/libjpeg

$(B)/host/tp.a: $(HOSTTP)
	mkdir -p $(B)/host
	for f in $(HOSTTP); do \
	    $(HOSTCC) -std=c89 -O1 $(SANFL) $(HOSTDEF) -c -o $(B)/host/$$(basename $$f .c).o $$f || exit 1; \
	done
	ar rcs $@ $(addprefix $(B)/host/,$(addsuffix .o,$(ZSRC) $(JSRC)))

hosttest: $(B)/host/tp.a
	mkdir -p $(B)
	$(HOSTCC) -std=c89 -pedantic -Wall -Wextra -Werror $(SANFL) -Isrc -I$(LIBDIR)/include -I$(LIBDIR)/src $(HOSTDEF) \
	    -o $(B)/test_caps src/caps.c src/imgmem.c src/palcore.c $(HOSTLIB) tests/test_caps.c $(B)/host/tp.a
	$(B)/test_caps
	$(HOSTCC) -std=c89 -pedantic -Wall -Wextra -Werror $(SANFL) -Isrc -I$(LIBDIR)/include -I$(LIBDIR)/src $(HOSTDEF) \
	    -o $(B)/test_prepass src/prepass.c src/caps.c src/imgmem.c $(HOSTLIB) tests/test_prepass.c $(B)/host/tp.a
	$(B)/test_prepass
	$(HOSTCC) -std=c89 -pedantic -Wall -Wextra -Werror $(SANFL) -Isrc -I$(LIBDIR)/include -I$(LIBDIR)/src $(HOSTDEF) \
	    -o $(B)/hello_dump src/caps.c src/palcore.c $(HOSTLIB) tests/hello_dump.c $(B)/host/tp.a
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

clean:
	rm -rf $(B)
