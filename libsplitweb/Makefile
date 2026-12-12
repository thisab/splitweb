# libsplitweb: build and test (GNU make, run from this directory).
#
#   make test        GCC, strict C89 warnings as errors, run the test suite
#   make clang       the same with Clang
#   make sanitize    Clang with ASan and UBSan, run the test suite
#   make fuzz        build the libFuzzer target (run: see README.md)
#   make s390x       static big-endian build; make s390x-run runs it under qemu-user
#   make watcom      OpenWatcom v2: Win32 console sw_test.exe (486, no FPU) and a
#                    16-bit compile of the library (WATCOM must point to the install)
#   make owlinux     OpenWatcom v2 build of the tests for Linux, run on this host (D4;
#                    with JPEG=turbo-mmx the MMX routines run); make owlinux-qemu also
#                    runs it under qemu-i386 CPU models (QEMU_CPUS)
#   make w98         package build/ow/sw_test.exe and tests/run98.bat in build/w98
#                    for a manual run on Windows 98 (see README.md)
#   make measure     code size and stack usage (GCC)
#   make differential  compare with the Python reference on the vectors and mutations
#   make memory      generate the workload streams and measure the 2, 4 and 8 MiB
#                    profiles (build/sw_mem; see docs/BENCHMARKS.md)
#   make clean

CC      ?= gcc
WARN     = -std=c89 -pedantic -Wall -Wextra -Werror
B       ?= build
CORPUS  := $(B)/jpeg-corpus
LIB      = src/sw_decode.c src/sw_tlv.c src/sw_util.c src/sw_doc.c src/sw_session.c src/sw_render.c src/sw_encode.c src/sw_image.c \
           src/sw_codec.c src/sw_pal8_lut.c src/sw_pal8_inverse.c src/sw_inflate.c src/sw_jpeg.c src/sw_jmem.c src/sw_store.c \
           src/sw_jsimd.c src/sw_cpu.c

# Vendored codec subsets (third_party/, D-133). Upstream files are compiled
# unchanged with their own warning flags (no -Werror); jmemnobs.c, jerror.c
# and jdatasrc.c are vendored but not built.
include ../third_party/codecs.mk
ifneq ($(JPEG),ijg)
override B := $(B)/$(JPEG)
endif
# COUNT=0: performance build without the MMX call counting (SW_SIMD_NOCOUNT, D4 closure),
# in its own build directory; the default (COUNT=1) is the diagnostic build.
COUNT   ?= 1
ifeq ($(COUNT),0)
override B := $(B)/nocount
JPEG_DEF += -DSW_SIMD_NOCOUNT
endif
CODECDEF = -DNO_GZIP -DZ_SOLO -Dz_off_t=long $(JPEG_DEF)
CODECINC = -I$(TP)/zlib $(JPEG_INC)
TPWARN   = -std=c89 -pedantic -Wall
INC      = -Iinclude -Itests -Isrc $(CODECINC) $(CODECDEF)
# $(call tpobj,compiler,flags,dir): the codec objects of one build.
tpobj    = mkdir -p $(3) && for f in $(CODECSRC); do \
           $(1) $(TPWARN) $(2) $(CODECDEF) $(CODECINC) -c -o $(3)/$$(basename $$f .c).o $$f || exit 1; done
tp_o     = $(addprefix $(B)/tp/$(1)/,$(notdir $(CODECSRC:.c=.o)))
TESTSUP  = tests/describe.c tests/testalloc.c tests/cp_tables.c tests/sha256.c
TESTSRC  = $(TESTSUP) tests/test_main.c tests/test_codec.c tests/test_store.c $(B)/vectors_data.c $(B)/codec_data.c
TESTHEAD = tests/jpeg_turbo_hashes.h tests/jpeg_opts_ijg.h tests/jpeg_opts_turbo.h
VECTORS  = $(wildcard ../protocol/vectors/*.vec ../protocol/vectors/*.bin ../protocol/vectors/*.txt) tests/reference_only.py ../refclient/splitweb/*.py
PYTHON  ?= python3

.PHONY: all test check-pal8-lut tolerance jpeg-study jpeg-corpus-fetch jpeg-corpus-study bench bench-w32 clang memory sanitize fuzz s390x s390x-run watcom owlinux owlinux-qemu owlinux-trace d4-bench-w32 d4-bench-owl d5-bench-w32 d5-bench-owl w98 measure differential clean

all: test

$(B):
	mkdir -p $(B)

$(B)/vectors_data.c: tests/gen_vectors.py $(VECTORS) | $(B)
	$(PYTHON) tests/gen_vectors.py $@

$(B)/codec_data.c: tests/gen_codec_data.py $(wildcard tests/jpeg/*.jpg) | $(B)
	$(PYTHON) tests/gen_codec_data.py $@

$(B)/tp/gcc/stamp: $(CODEC_INPUTS) Makefile
	$(call tpobj,$(CC),-O2 -g,$(B)/tp/gcc)
	touch $@

$(B)/sw_test: $(LIB) $(TESTSRC) $(TESTHEAD) include/splitweb.h src/sw_internal.h src/sw_codec.h $(B)/tp/gcc/stamp | $(B)
	$(CC) $(WARN) $(INC) -O2 -g -o $@ $(LIB) $(TESTSRC) $(call tp_o,gcc)

check-pal8-lut:
	$(PYTHON) tools/gen_pal8_lut.py --check

test: check-pal8-lut $(B)/sw_test
	$(B)/sw_test -q

# C2d accuracy and workspace report (Pillow; corpus generated, not kept).
$(B)/sw_jpegdec: $(LIB) tests/sw_jpegdec.c tests/testalloc.c include/splitweb.h src/sw_codec.h $(B)/tp/gcc/stamp | $(B)
	$(CC) $(WARN) $(INC) -O2 -g -o $@ $(LIB) tests/sw_jpegdec.c tests/testalloc.c $(call tp_o,gcc)

tolerance: $(B)/sw_jpegdec
	$(PYTHON) tests/jpeg_tolerance.py $(B)/sw_jpegdec $(B)/tolerance

# C2d review: both decoders against the original images, by subsampling.
jpeg-study: $(B)/sw_jpegdec
	$(PYTHON) tests/jpeg_study.py $(B)/sw_jpegdec $(B)/study

# C2g g6: photograph corpus (Wikimedia Commons, CC0/PD; network access) and the fidelity study.
# The originals stay in $(B)/jpeg-corpus (ignored); the fetch verifies every recorded SHA-256.
jpeg-corpus-fetch:
	$(PYTHON) tests/jpeg_corpus/fetch.py $(CORPUS)

# Controlled decoder benchmark (checkpoint D preparation): inputs from the fetched g6 corpus,
# host run (hash check; host times are not results), and the Win32 package.
$(B)/sw_bench: $(LIB) tests/sw_bench.c tests/testalloc.c tests/sha256.c include/splitweb.h src/sw_codec.h $(B)/tp/gcc/stamp | $(B)
	$(CC) $(WARN) $(INC) -O2 -g -o $@ $(LIB) tests/sw_bench.c tests/testalloc.c tests/sha256.c $(call tp_o,gcc)

bench: $(B)/sw_bench $(B)/sw_jpegdec
	$(PYTHON) tests/bench/gen_bench.py $(B)/sw_jpegdec $(CORPUS) $(B)/bench
	$(B)/sw_bench -n 5 -o $(B)/bench/host.txt $(B)/bench/BENCH.DAT

$(B)/sw_pal8_bench: $(LIB) tests/sw_pal8_bench.c tests/testalloc.c include/splitweb.h src/sw_codec.h $(B)/tp/gcc/stamp | $(B)
	$(CC) $(WARN) $(INC) -O2 -g -o $@ $(LIB) tests/sw_pal8_bench.c tests/testalloc.c $(call tp_o,gcc)

$(B)/sw_d3_bench: $(LIB) tests/sw_d3_bench.c tests/testalloc.c tests/sha256.c include/splitweb.h src/sw_codec.h $(B)/tp/gcc/stamp | $(B)
	$(CC) $(WARN) $(INC) -O2 -g -o $@ $(LIB) tests/sw_d3_bench.c tests/testalloc.c tests/sha256.c $(call tp_o,gcc)

pal8-bench-w32: watcom
	INCLUDE=$(WATCOM)/h:$(WATCOM)/h/nt wcc386 $(OWBENCH) -fo=$(B)/ow/sw_pal8_bench.obj tests/sw_pal8_bench.c
	cd $(B)/ow && wlink option quiet system nt option map=sw_pal8_bench.map name pal8_d2.exe \
	    file { $(addsuffix .obj,$(OWLIB)) testalloc.obj sw_pal8_bench.obj $(OWTPOBJ) }

d3-bench-w32: watcom
	INCLUDE=$(WATCOM)/h:$(WATCOM)/h/nt wcc386 $(OWBENCH) $(JPEG_DEF) -fo=$(B)/ow/sw_d3_bench.obj tests/sw_d3_bench.c
	cd $(B)/ow && wlink option quiet system nt option map=sw_d3_bench.map name d3_$(JPEG).exe \
	    file { $(addsuffix .obj,$(OWLIB)) testalloc.obj sha256.obj sw_d3_bench.obj $(OWTPOBJ) }

# D4 (JPEG=turbo-mmx only): one executable that decodes the D3 streams with the MMX routines
# forced off and in the automatic mode, interleaved (tests/sw_d4_bench.c); d4-bench-owl builds
# the same program for Linux with OpenWatcom and runs it on this host (functional check: hashes
# and dispatch; host times are not P233 evidence).
d4-bench-w32: watcom
	test "$(JPEG)" = turbo-mmx
	INCLUDE=$(WATCOM)/h:$(WATCOM)/h/nt wcc386 $(OWBENCH) $(JPEG_DEF) -fo=$(B)/ow/sw_d4_bench.obj tests/sw_d4_bench.c
	cd $(B)/ow && wlink option quiet system nt option map=sw_d4_bench.map name d4_mmx.exe \
	    file { $(addsuffix .obj,$(OWLIB)) testalloc.obj sha256.obj sw_d4_bench.obj $(OWTPOBJ) }

d4-bench-owl: owlinux
	test "$(JPEG)" = turbo-mmx
	test -n "$(D3BENCH)"
	INCLUDE=$(WATCOM)/lh wcc386 $(OWLX) $(JPEG_DEF) -fo=$(B)/owl/sw_d4_bench.obj tests/sw_d4_bench.c
	cd $(B)/owl && wlink option quiet system linux name sw_d4_bench file { $(addsuffix .obj,$(OWLIB) testalloc sha256 sw_d4_bench) $(OWTPOBJ) }
	$(B)/owl/sw_d4_bench $(D3BENCH) $(B)/owl/d4bench.txt

# D5 (JPEG=turbo-mmx only): decoder settings x scalar/MMX on the D3 streams
# (tests/sw_d5_bench.c). The default build is the diagnostic one (d5_diag.exe: equality,
# reference, MMX routines); COUNT=0 builds the performance one (d5_perf.exe: timings).
# D5CC=1 (with COUNT=0): the compiler-flag comparison build d5_cc.exe (RGB555, settings 0 and 3).
D5NAME = $(if $(D5CC),d5_cc,$(if $(filter 0,$(COUNT)),d5_perf,d5_diag))
D5DEF  = $(if $(D5CC),-DD5_CC)
d5-bench-w32: watcom
	test "$(JPEG)" = turbo-mmx
	INCLUDE=$(WATCOM)/h:$(WATCOM)/h/nt wcc386 $(OWBENCH) $(JPEG_DEF) $(D5DEF) -fo=$(B)/ow/sw_d5_bench.obj tests/sw_d5_bench.c
	cd $(B)/ow && wlink option quiet system nt option verbose option map=$(D5NAME).map name $(D5NAME).exe \
	    file { $(addsuffix .obj,$(OWLIB)) testalloc.obj sha256.obj sw_d5_bench.obj $(OWTPOBJ) }

d5-bench-owl: owlinux
	test "$(JPEG)" = turbo-mmx
	test -n "$(D3BENCH)"
	INCLUDE=$(WATCOM)/lh wcc386 $(OWLX) $(JPEG_DEF) $(D5DEF) -fo=$(B)/owl/sw_d5_bench.obj tests/sw_d5_bench.c
	cd $(B)/owl && wlink option quiet system linux name sw_d5_bench file { $(addsuffix .obj,$(OWLIB) testalloc sha256 sw_d5_bench) $(OWTPOBJ) }
	$(B)/owl/sw_d5_bench $(D3BENCH) $(B)/owl/d5bench.txt

d3-pair-w32:
	mkdir -p $(B)/ow
	INCLUDE=$(WATCOM)/h:$(WATCOM)/h/nt wcc386 $(OWBENCH) -fo=$(B)/ow/d3_pair.obj tests/d3_pair.c
	cd $(B)/ow && wlink option quiet system nt name d3_pair.exe file { d3_pair.obj }

# sw_bench.c includes windows.h (QueryPerformanceCounter): compiled without -za.
OWBENCH = -q -bt=nt -4r -fpc -ox -wx -we -Iinclude -Itests -Isrc
bench-w32: watcom bench
	INCLUDE=$(WATCOM)/h:$(WATCOM)/h/nt wcc386 $(OWBENCH) -fo=$(B)/ow/sw_bench.obj tests/sw_bench.c
	cd $(B)/ow && wlink option quiet system nt option map=sw_bench.map name sw_bench.exe \
	    file { $(addsuffix .obj,$(OWLIB)) testalloc.obj sha256.obj sw_bench.obj $(OWTPOBJ) }
	mkdir -p $(B)/w98bench
	cp $(B)/ow/sw_bench.exe $(B)/w98bench/SW_BENCH.EXE
	cp $(B)/bench/BENCH.DAT $(B)/w98bench/BENCH.DAT
	$(call jpeg_notices,$(B)/w98bench)
	cd $(B)/w98bench && sha256sum SW_BENCH.EXE BENCH.DAT $(JPEG_NOTICE_FILES) > SHA256.TXT

jpeg-corpus-study: $(B)/sw_jpegdec
	$(PYTHON) tests/jpeg_corpus/study.py $(B)/sw_jpegdec $(CORPUS) $(B)/jpeg-study
	$(PYTHON) tests/jpeg_corpus/summarize.py $(B)/jpeg-study $(B)/jpeg-study/summary

clang: $(B)/vectors_data.c $(B)/codec_data.c
	$(call tpobj,clang,-O2 -g,$(B)/tp/clang)
	clang $(WARN) $(INC) -O2 -g -o $(B)/sw_test_clang $(LIB) $(TESTSRC) $(call tp_o,clang)
	$(B)/sw_test_clang -q

SANFLAGS = -O1 -g -fsanitize=address,undefined -fno-sanitize-recover=all -fno-omit-frame-pointer
# The vendored objects alone use tests/ubsan_vendored.ignore: shift-base is
# not reported in the four libjpeg functions listed there (signed left
# shifts by design; undefined in C99 and C11, not made defined by this).
# Every other check stays on for them, and libsplitweb's own sources keep
# all checks.
TPSAN    = $(SANFLAGS)
ifeq ($(JPEG),ijg)
TPSAN   += -fsanitize-ignorelist=tests/ubsan_vendored.ignore
endif

sanitize: $(B)/vectors_data.c $(B)/codec_data.c
	$(call tpobj,clang,$(TPSAN),$(B)/tp/asan)
	clang $(WARN) $(INC) $(SANFLAGS) -o $(B)/sw_test_asan $(LIB) $(TESTSRC) $(call tp_o,asan)
	$(B)/sw_test_asan -q

fuzz: | $(B)
	$(call tpobj,clang,$(TPSAN),$(B)/tp/asan)
	clang $(WARN) $(INC) -O1 -g \
	    -fsanitize=fuzzer,address,undefined -fno-sanitize-recover=all \
	    -o $(B)/fuzz_decoder $(LIB) $(TESTSUP) tests/fuzz_decoder.c $(call tp_o,asan)
	$(PYTHON) tests/make_seeds.py $(B)/seeds

$(B)/sw_describe: $(LIB) $(TESTSUP) tests/sw_describe_main.c $(B)/tp/gcc/stamp | $(B)
	$(CC) $(WARN) $(INC) -O2 -o $@ $(LIB) $(TESTSUP) tests/sw_describe_main.c $(call tp_o,gcc)

$(B)/sw_mem: $(LIB) tests/sw_mem.c include/splitweb.h src/sw_internal.h src/sw_codec.h $(B)/tp/gcc/stamp | $(B)
	$(CC) $(WARN) $(INC) -O2 -o $@ $(LIB) tests/sw_mem.c $(call tp_o,gcc)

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

# tests/regress: inputs kept for a past defect (describe_memory.py: the checker's memory
# must follow the bytes decoded, not a declared decoded_size). They sort after the seeds,
# so the seeds' mutations are unchanged.
differential: $(B)/sw_describe
	$(PYTHON) tests/describe_memory.py $(B)/sw_describe
	$(PYTHON) tests/make_seeds.py $(B)/seeds
	$(PYTHON) tests/differential.py $(B)/sw_describe $(B)/seeds tests/regress --mutations 200 --decoder
	$(PYTHON) tests/differential.py $(B)/sw_describe $(B)/seeds tests/regress --mutations 200

s390x: $(B)/vectors_data.c $(B)/codec_data.c
	$(call tpobj,s390x-linux-gnu-gcc,-O2,$(B)/tp/s390x)
	s390x-linux-gnu-gcc $(WARN) $(INC) -O2 -static -o $(B)/sw_test_s390x $(LIB) $(TESTSRC) $(call tp_o,s390x)

s390x-run: s390x
	qemu-s390x $(B)/sw_test_s390x -q

# OpenWatcom v2. -bt=nt: Win32; -4r: 486 instruction set and register calling
# convention; -fpc: any floating point (none in project-owned code; the vendored
# libjpeg float IDCT is linked but not selected, docs/d/D-UPSTREAM-REUSE.md
# section 5) becomes OpenWatcom run-time calls, never inline x87; -za: strict ANSI C; -wx -we: all warnings, as errors.
# Codec objects use the same flags without -wx -we. The 16-bit compiles are
# historical portability evidence (D-133) and are built without codecs.
OWCODEC = -dNO_GZIP -dZ_SOLO -dz_off_t=long -I$(TP)/zlib $(JPEG_INC) $(JPEG_DEF)
OWFLAGS = -q -bt=nt -4r -fpc -ox -za -wx -we -Iinclude -Itests -Isrc $(OWCODEC)
OWTP    = -q -bt=nt -4r -fpc -ox -za $(OWCODEC)
OW16    = -q -bt=dos -0 -fpc -ox -za -wx -we -Iinclude -dSW_NO_CODECS
OWLIB   = sw_decode sw_tlv sw_util sw_doc sw_session sw_render sw_encode sw_image sw_codec sw_pal8_lut sw_pal8_inverse sw_inflate sw_jpeg sw_jmem sw_store \
          sw_jsimd sw_cpu
OWOBJ   = $(OWLIB) describe testalloc cp_tables sha256 test_main test_codec test_store vectors_data codec_data
OWTPOBJ = $(addprefix tp/,$(notdir $(CODECSRC:.c=.obj)) $(JPEG_MMX_OBJ))

watcom: $(B)/vectors_data.c $(B)/codec_data.c
	mkdir -p $(B)/ow $(B)/ow/16
	for f in $(LIB) $(TESTSUP) tests/test_main.c tests/test_codec.c tests/test_store.c $(B)/vectors_data.c $(B)/codec_data.c; do \
	    n=$$(basename $$f .c); \
	    INCLUDE=$(WATCOM)/h:$(WATCOM)/h/nt wcc386 $(OWFLAGS) -fo=$(B)/ow/$$n.obj $$f || exit 1; \
	done
	mkdir -p $(B)/ow/tp
	for f in $(CODECSRC); do \
	    n=$$(basename $$f .c); \
	    INCLUDE=$(WATCOM)/h:$(WATCOM)/h/nt wcc386 $(OWTP) -fo=$(B)/ow/tp/$$n.obj -fr=$(B)/ow/tp/$$n.err $$f || exit 1; \
	done
	$(if $(JPEG_MMX_OBJ),$(call nasm_mmx,$(B)/ow/tp))
	cd $(B)/ow && wlink option quiet system nt option map=sw_test.map name sw_test.exe \
	    file { $(addsuffix .obj,$(OWOBJ)) $(OWTPOBJ) }
	INCLUDE=$(WATCOM)/h:$(WATCOM)/h/nt wcc386 $(OWFLAGS) -fo=$(B)/ow/sw_mem.obj tests/sw_mem.c
	cd $(B)/ow && wlink option quiet system nt name sw_mem.exe \
	    file { $(addsuffix .obj,$(OWLIB)) sw_mem.obj $(OWTPOBJ) }
	for m in ms mc ml; do for f in $(LIB); do \
	    INCLUDE=$(WATCOM)/h wcc $(OW16) -$$m -fo=$(B)/ow/16/$$(basename $$f .c)_$$m.obj $$f || exit 1; \
	done; done

# OpenWatcom 32-bit for Linux (D4): the library tests built by the compiler, flags and calling
# conventions of the Win32 build (with the MMX objects in JPEG=turbo-mmx), run on the
# development host. owlinux-qemu runs the same executable under qemu-i386 with the CPU models
# of QEMU_CPUS; CPUID then reports their features, and the test output shows what the
# dispatcher chose. Emulation only: QEMU executes MMX instructions whatever the model, and
# none of this is evidence for real hardware.
OWLX    = -q -bt=linux -4r -fpc -ox -za -wx -we -Iinclude -Itests -Isrc $(OWCODEC)
OWLXTP  = -q -bt=linux -4r -fpc -ox -za $(OWCODEC)
QEMU_CPUS ?= 486 pentium pentium2

owlinux: $(B)/vectors_data.c $(B)/codec_data.c
	mkdir -p $(B)/owl/tp
	for f in $(LIB) $(TESTSUP) tests/test_main.c tests/test_codec.c tests/test_store.c tests/jsimd_probe.c $(B)/vectors_data.c $(B)/codec_data.c; do \
	    INCLUDE=$(WATCOM)/lh wcc386 $(OWLX) -fo=$(B)/owl/$$(basename $$f .c).obj $$f || exit 1; \
	done
	for f in $(CODECSRC); do \
	    n=$$(basename $$f .c); \
	    INCLUDE=$(WATCOM)/lh wcc386 $(OWLXTP) -fo=$(B)/owl/tp/$$n.obj -fr=$(B)/owl/tp/$$n.err $$f || exit 1; \
	done
	$(if $(JPEG_MMX_OBJ),$(call nasm_mmx,$(B)/owl/tp))
	cd $(B)/owl && wlink option quiet system linux name sw_test file { $(addsuffix .obj,$(OWOBJ)) $(OWTPOBJ) }
	cd $(B)/owl && wlink option quiet system linux name jsimd_probe file { $(addsuffix .obj,$(OWLIB) testalloc codec_data jsimd_probe) $(OWTPOBJ) }
	$(B)/owl/sw_test -q

owlinux-qemu: owlinux
	for c in $(QEMU_CPUS); do \
	    echo "== qemu-i386 -cpu $$c"; \
	    qemu-i386 -cpu $$c $(B)/owl/sw_test -q > $(B)/owl/qemu-$$c.log 2>&1 || { tail -20 $(B)/owl/qemu-$$c.log; exit 1; }; \
	    grep -E 'codec SIMD|RESULT' $(B)/owl/qemu-$$c.log; \
	done

# owlinux-trace: jsimd_probe (three AUTO decodes) under qemu-i386 -d in_asm for each model of
# QEMU_CPUS; tests/qemu_trace_isa.py classifies every translated guest instruction. A model whose
# CPUID clears the MMX bit must translate no MMX instruction and nothing beyond 486/387 except
# cpuid; a model that sets it must translate MMX with emms. Emulated reachability only, never
# hardware evidence.
owlinux-trace: owlinux
	for c in $(QEMU_CPUS); do \
	    echo "== qemu-i386 -cpu $$c"; \
	    qemu-i386 -cpu $$c -d in_asm -D $(B)/owl/trace-$$c.log $(B)/owl/jsimd_probe > $(B)/owl/probe-$$c.txt 2>&1 || { cat $(B)/owl/probe-$$c.txt; exit 1; }; \
	    cat $(B)/owl/probe-$$c.txt; \
	    e=yes; grep -q 'cpu mmx 0' $(B)/owl/probe-$$c.txt && e=no; \
	    $(PYTHON) tests/qemu_trace_isa.py $(B)/owl/trace-$$c.log --expect-mmx $$e || exit 1; \
	done

w98: watcom
	mkdir -p $(B)/w98
	cp $(B)/ow/sw_test.exe $(B)/w98/SW_TEST.EXE
	cp tests/run98.bat $(B)/w98/RUN.BAT
	$(call jpeg_notices,$(B)/w98)
	cd $(B)/w98 && sha256sum SW_TEST.EXE RUN.BAT $(JPEG_NOTICE_FILES) > SHA256.TXT

measure: | $(B)
	mkdir -p $(B)/gcc
	for O in O2 Os; do for f in $(LIB); do \
	    $(CC) $(WARN) $(INC) -$$O -fstack-usage -c -o $(B)/gcc/$$(basename $$f .c)_$$O.o $$f || exit 1; \
	done; done
	$(call tpobj,$(CC),-O2 -fstack-usage,$(B)/gcc/tp)
	size $(B)/gcc/*.o
	sort -t'	' -k2 -nr $(B)/gcc/*_O2.su | head -8
	sort -t'	' -k2 -nr $(B)/gcc/tp/*.su | head -8

clean:
	rm -rf $(B)
