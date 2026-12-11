# Compile-only check of the vendored codec subsets (C2c): GCC and Clang in C89, OpenWatcom
# 32-bit flat and 16-bit compact and large. Nothing is linked; decoding comes in C2d.
# Usage: make -C third_party check [WATCOM=<OpenWatcom root>]

B      = build
ZDEFS  = NO_GZIP Z_SOLO z_off_t=long
ZSRC   = $(wildcard zlib/*.c)
JSRC   = $(wildcard libjpeg/*.c)
HOST   = -std=c89 -pedantic -Wall -O2 -c

check: verify
	mkdir -p $(B)
	for f in $(ZSRC); do n=$$(basename $$f .c); \
	    for cc in gcc clang; do \
	        $$cc $(HOST) $(addprefix -D,$(ZDEFS)) -Izlib -o $(B)/z_$${n}_$$cc.o $$f || exit 1; \
	    done; \
	done
	for f in $(JSRC); do n=$$(basename $$f .c); \
	    for cc in gcc clang; do \
	        $$cc $(HOST) -Ilibjpeg -o $(B)/j_$${n}_$$cc.o $$f 2>/dev/null || exit 1; \
	    done; \
	done
	if [ -n "$(WATCOM)" ]; then \
	    for f in $(ZSRC); do n=$$(basename $$f .c); \
	        INCLUDE=$(WATCOM)/h:$(WATCOM)/h/nt wcc386 -q -bt=nt -4r -fpc -ox -za \
	            $(addprefix -d,$(ZDEFS)) -Izlib -fo=$(B)/z_$$n.obj -fr=$(B)/z_$$n.err $$f || exit 1; \
	        for m in mc ml; do \
	            INCLUDE=$(WATCOM)/h wcc -q -bt=dos -0 -fpc -ox -za -$$m $(addprefix -d,$(ZDEFS)) \
	                -Izlib -fo=$(B)/z_$${n}_$$m.obj -fr=$(B)/z_$${n}_$$m.err $$f || exit 1; \
	        done; \
	    done; \
	    for f in $(JSRC); do n=$$(basename $$f .c); \
	        INCLUDE=$(WATCOM)/h:$(WATCOM)/h/nt wcc386 -q -bt=nt -4r -fpc -ox -za \
	            -Ilibjpeg -fo=$(B)/j_$$n.obj -fr=$(B)/j_$$n.err $$f >/dev/null || exit 1; \
	        for m in mc ml; do \
	            INCLUDE=$(WATCOM)/h wcc -q -bt=dos -0 -fpc -ox -za -$$m -Ilibjpeg \
	                -fo=$(B)/j_$${n}_$$m.obj -fr=$(B)/j_$${n}_$$m.err $$f >/dev/null || exit 1; \
	        done; \
	    done; \
	else echo "WATCOM not set: OpenWatcom compilation skipped"; fi
	@echo "third_party: zlib and libjpeg subsets compile"

# The vendored upstream files are unchanged (PROVENANCE).
verify:
	cd zlib && sha256sum -c --quiet UPSTREAM.sha256
	cd libjpeg && sha256sum -c --quiet UPSTREAM.sha256
	cd libjpeg && sha256sum -c --quiet CONFIG.sha256
	cd libjpeg-turbo && sha256sum -c --quiet UPSTREAM.sha256 CONFIG.sha256

clean:
	rm -f $(B)/*.o $(B)/*.obj $(B)/*.err

.PHONY: check verify clean
