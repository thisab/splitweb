# Splitweb Win32 client (milestone 2.5c): OpenWatcom v2 cross-build.
#
#   make            build/SPLITWEB.EXE (WATCOM must point to the install,
#                   and its binl64 directory be on PATH)
#   make fixtures   generate the local test fixtures and scripts (Python), and
#                   the network-mode files for the server at SW_SERVER
#                   (default 127.0.0.1; given on the command line, never stored)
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
# inline x87 (the client uses no floating point).

LIBDIR  = ../libsplitweb/v03
B       = build
PYTHON ?= python3
SW_SERVER ?= 127.0.0.1
LIBSRC  = sw_decode sw_tlv sw_util sw_doc sw_session sw_render sw_encode
APPSRC  = main doc view draw test net dl dlwin dlname settings cfgcheck uitext pal palcore mask maskpx tmask
HOSTCC ?= cc
# the palette host tests run with the sanitizers where the host compiler has them
SANFL  ?= -g -fsanitize=address,undefined
LIBFL   = -q -bt=nt -4r -fpc -ox -za -wx -we -I$(LIBDIR)/include
APPFL   = -q -bt=nt -4r -fpc -ox -wx -we -I$(LIBDIR)/include -Isrc
OWINC   = INCLUDE=$(WATCOM)/h:$(WATCOM)/h/nt

.PHONY: all fixtures package check hosttest clean

all: $(B)/SPLITWEB.EXE

$(B)/SPLITWEB.EXE: $(addprefix src/,$(addsuffix .c,$(APPSRC))) src/sw_win.h src/dlname.h src/cfgcheck.h src/uitext.h src/pal.h src/palcore.h \
                   $(addprefix $(LIBDIR)/src/,$(addsuffix .c,$(LIBSRC))) $(LIBDIR)/include/splitweb.h
	mkdir -p $(B)/obj
	for f in $(LIBSRC); do \
	    $(OWINC) wcc386 $(LIBFL) -fo=$(B)/obj/$$f.obj $(LIBDIR)/src/$$f.c || exit 1; \
	done
	for f in $(APPSRC); do \
	    $(OWINC) wcc386 $(APPFL) -fo=$(B)/obj/$$f.obj src/$$f.c || exit 1; \
	done
	cd $(B)/obj && wlink option quiet system win95 option map=../splitweb.map \
	    name ../SPLITWEB.EXE file { $(addsuffix .obj,$(LIBSRC) $(APPSRC)) }

fixtures:
	mkdir -p $(B)/fix
	$(PYTHON) tests/gen_scenes.py $(B)/fix
	$(PYTHON) tests/gen_net.py $(B)/fix --server $(SW_SERVER)

package: all fixtures
	rm -rf $(B)/pkg
	mkdir -p $(B)/pkg
	cp $(B)/SPLITWEB.EXE $(B)/fix/* $(B)/pkg/
	cd $(B)/pkg && sha256sum * > ../SHA256.TXT

check: all hosttest
	$(PYTHON) tests/check_exe.py $(B)/SPLITWEB.EXE

hosttest:
	mkdir -p $(B)
	$(HOSTCC) -std=c89 -pedantic -Wall -Wextra -Werror -Isrc -o $(B)/test_dlname src/dlname.c tests/test_dlname.c
	$(B)/test_dlname
	$(HOSTCC) -std=c89 -pedantic -Wall -Wextra -Werror -Isrc -o $(B)/test_cfgcheck src/cfgcheck.c tests/test_cfgcheck.c
	$(B)/test_cfgcheck
	$(HOSTCC) -std=c89 -pedantic -Wall -Wextra -Werror $(SANFL) -Isrc -o $(B)/test_uitext src/uitext.c tests/test_uitext.c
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
