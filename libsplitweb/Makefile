# libsplitweb: build and test (GNU make, run from this directory).
#
#   make test        GCC, strict C89 warnings as errors, run the test suite
#   make clang       the same with Clang
#   make sanitize    Clang with ASan and UBSan, run the test suite
#   make fuzz        build the libFuzzer target (run: see README.md)
#   make s390x       static big-endian build; make s390x-run runs it under qemu-user
#   make watcom      OpenWatcom v2: Win32 console sw_test.exe (486, no FPU) and a
#                    16-bit compile of the library (WATCOM must point to the install)
#   make w98         package build/ow/sw_test.exe and tests/run98.bat in build/w98
#                    for a manual run on Windows 98 (see README.md)
#   make measure     code size and stack usage (GCC)
#   make differential  compare with the Python reference on the vectors and mutations
#   make memory      generate the workload streams and measure the 2, 4 and 8 MiB
#                    profiles (build/sw_mem; see docs/BENCHMARKS.md)
#   make clean

CC      ?= gcc
WARN     = -std=c89 -pedantic -Wall -Wextra -Werror
INC      = -Iinclude -Itests
B        = build
LIB      = src/sw_decode.c src/sw_tlv.c src/sw_util.c src/sw_doc.c src/sw_session.c src/sw_render.c src/sw_encode.c src/sw_image.c
TESTSUP  = tests/describe.c tests/testalloc.c tests/cp_tables.c
TESTSRC  = $(TESTSUP) tests/test_main.c $(B)/vectors_data.c
VECTORS  = $(wildcard ../protocol/vectors/*.vec ../protocol/vectors/*.bin ../protocol/vectors/*.txt) tests/reference_only.py ../refclient/splitweb/*.py
PYTHON  ?= python3

.PHONY: all test clang memory sanitize fuzz s390x s390x-run watcom w98 measure differential clean

all: test

$(B):
	mkdir -p $(B)

$(B)/vectors_data.c: tests/gen_vectors.py $(VECTORS) | $(B)
	$(PYTHON) tests/gen_vectors.py $@

$(B)/sw_test: $(LIB) $(TESTSRC) include/splitweb.h src/sw_internal.h | $(B)
	$(CC) $(WARN) $(INC) -O2 -g -o $@ $(LIB) $(TESTSRC)

test: $(B)/sw_test
	$(B)/sw_test -q

clang: $(B)/vectors_data.c
	clang $(WARN) $(INC) -O2 -g -o $(B)/sw_test_clang $(LIB) $(TESTSRC)
	$(B)/sw_test_clang -q

sanitize: $(B)/vectors_data.c
	clang $(WARN) $(INC) -O1 -g -fsanitize=address,undefined -fno-sanitize-recover=all \
	    -fno-omit-frame-pointer -o $(B)/sw_test_asan $(LIB) $(TESTSRC)
	$(B)/sw_test_asan -q

fuzz: | $(B)
	clang $(WARN) $(INC) -O1 -g \
	    -fsanitize=fuzzer,address,undefined -fno-sanitize-recover=all \
	    -o $(B)/fuzz_decoder $(LIB) $(TESTSUP) tests/fuzz_decoder.c
	$(PYTHON) tests/make_seeds.py $(B)/seeds

$(B)/sw_describe: $(LIB) $(TESTSUP) tests/sw_describe_main.c | $(B)
	$(CC) $(WARN) $(INC) -O2 -o $@ $(LIB) $(TESTSUP) tests/sw_describe_main.c

$(B)/sw_mem: $(LIB) tests/sw_mem.c include/splitweb.h src/sw_internal.h | $(B)
	$(CC) $(WARN) $(INC) -O2 -o $@ $(LIB) tests/sw_mem.c

# Workload streams for each profile (D-072): an adapting server, the five
# sites once and a sequence with revisits, and a server that does not adapt.
SITES   = wikipedia,hn,github,g1,discourse
REVISIT = g1,wikipedia,g1,discourse,github,hn,wikipedia
GEN     = $(PYTHON) tests/workloads/gen_workload.py
W       = $(B)/workloads
GEN2    = --format pal8 --max-message 16384 --image-budget 655360 --document-budget 314572
GEN4    = --format rgb555 --max-message 65536 --image-budget 917504 --document-budget 367001
GEN8    = --format rgb555 --max-message 65536 --image-budget 3145728 --document-budget 838860

$(W)/stamp: tests/workloads/gen_workload.py tests/workloads/profiles.json
	mkdir -p $(W)
	for p in 2 4 8; do \
	    case $$p in 2) g="$(GEN2)";; 4) g="$(GEN4)";; 8) g="$(GEN8)";; esac; \
	    $(GEN) -o $(W)/SITES$$p.BIN --sequence $(SITES) $$g || exit 1; \
	    $(GEN) -o $(W)/REVIS$$p.BIN --sequence $(REVISIT) $$g || exit 1; \
	    $(GEN) -o $(W)/NOADP$$p.BIN --sequence $(SITES) --no-adapt $$g || exit 1; \
	done
	touch $@

memory: $(B)/sw_mem $(W)/stamp
	for p in 2 4 8; do \
	    $(B)/sw_mem $$p $(W)/SITES$$p.BIN $(W)/REVIS$$p.BIN $(W)/NOADP$$p.BIN; \
	    $(B)/sw_mem $$p -p $(W)/SITES$$p.BIN; \
	done

differential: $(B)/sw_describe
	$(PYTHON) tests/make_seeds.py $(B)/seeds
	$(PYTHON) tests/differential.py $(B)/sw_describe $(B)/seeds --mutations 200 --decoder
	$(PYTHON) tests/differential.py $(B)/sw_describe $(B)/seeds --mutations 200

s390x: $(B)/vectors_data.c
	s390x-linux-gnu-gcc $(WARN) $(INC) -O2 -static -o $(B)/sw_test_s390x $(LIB) $(TESTSRC)

s390x-run: s390x
	qemu-s390x $(B)/sw_test_s390x -q

# OpenWatcom v2. -bt=nt: Win32; -4r: 486 instruction set and register calling
# convention; -fpc: floating point (none in the library) through library calls,
# never inline x87; -za: strict ANSI C; -wx -we: all warnings, as errors.
OWFLAGS = -q -bt=nt -4r -fpc -ox -za -wx -we -Iinclude -Itests
OW16    = -q -bt=dos -0 -fpc -ox -za -wx -we -Iinclude
OWOBJ   = sw_decode sw_tlv sw_util sw_doc sw_session sw_render sw_encode sw_image describe testalloc cp_tables test_main vectors_data

watcom: $(B)/vectors_data.c
	mkdir -p $(B)/ow $(B)/ow/16
	for f in $(LIB) $(TESTSUP) tests/test_main.c $(B)/vectors_data.c; do \
	    n=$$(basename $$f .c); \
	    INCLUDE=$(WATCOM)/h:$(WATCOM)/h/nt wcc386 $(OWFLAGS) -fo=$(B)/ow/$$n.obj $$f || exit 1; \
	done
	cd $(B)/ow && wlink option quiet system nt option map=sw_test.map name sw_test.exe \
	    file { $(addsuffix .obj,$(OWOBJ)) }
	INCLUDE=$(WATCOM)/h:$(WATCOM)/h/nt wcc386 $(OWFLAGS) -fo=$(B)/ow/sw_mem.obj tests/sw_mem.c
	cd $(B)/ow && wlink option quiet system nt name sw_mem.exe \
	    file { sw_decode.obj sw_tlv.obj sw_util.obj sw_doc.obj sw_session.obj sw_render.obj sw_encode.obj sw_image.obj sw_mem.obj }
	for m in ms mc ml; do for f in $(LIB); do \
	    INCLUDE=$(WATCOM)/h wcc $(OW16) -$$m -fo=$(B)/ow/16/$$(basename $$f .c)_$$m.obj $$f || exit 1; \
	done; done

w98: watcom
	mkdir -p $(B)/w98
	cp $(B)/ow/sw_test.exe $(B)/w98/SW_TEST.EXE
	cp tests/run98.bat $(B)/w98/RUN.BAT
	cd $(B)/w98 && sha256sum SW_TEST.EXE RUN.BAT > SHA256.TXT

measure: | $(B)
	mkdir -p $(B)/gcc
	for O in O2 Os; do for f in $(LIB); do \
	    $(CC) $(WARN) -Iinclude -$$O -fstack-usage -c -o $(B)/gcc/$$(basename $$f .c)_$$O.o $$f || exit 1; \
	done; done
	size $(B)/gcc/*.o
	sort -t'	' -k2 -nr $(B)/gcc/*_O2.su | head -8

clean:
	rm -rf $(B)
