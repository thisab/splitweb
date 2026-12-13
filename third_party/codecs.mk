# Shared decoder source lists (included by the library and the Win32 build).
# Exactly one JPEG configuration is linked. turbo-mmx is the default (D-154).
#   JPEG=turbo-mmx  libjpeg-turbo 3.2.1 with its original-MMX decoder routines, selected at
#                   run time by Splitweb's dispatcher, scalar fallback (D4). The MMX objects
#                   exist only in the OpenWatcom 32-bit builds; host builds compile the same C
#                   with no SIMD backend (always the scalar path). Needs NASM 3.02.
#   JPEG=turbo      libjpeg-turbo 3.2.1, scalar only (D3)
#   JPEG=ijg        IJG libjpeg 9f (the default until D5)
# Every configuration other than ijg builds below $(B)/$(JPEG) (the default therefore in
# build/turbo-mmx), so objects of different decoders never share a directory.
JPEG ?= turbo-mmx
TP = ../third_party

ZSRC = $(addprefix $(TP)/zlib/,inflate.c inftrees.c inffast.c adler32.c zutil.c)

ifeq ($(JPEG),ijg)
JPEG_DIR = $(TP)/libjpeg
JPEG_INC = -I$(JPEG_DIR)
JPEG_INPUTS = $(wildcard $(JPEG_DIR)/*.h)
JSRC = $(addprefix $(JPEG_DIR)/,jdapimin.c jdapistd.c jdarith.c jdinput.c jdmarker.c \
       jdmaster.c jdhuff.c jdmainct.c jdcoefct.c jdpostct.c jddctmgr.c jidctfst.c \
       jidctflt.c jidctint.c jdsample.c jdcolor.c jquant1.c jquant2.c jdmerge.c \
       jaricom.c jcomapi.c jutils.c jmemmgr.c)
else ifneq ($(filter $(JPEG),turbo turbo-mmx),)
JPEG_DIR = $(TP)/libjpeg-turbo
JPEG_INC = -I$(JPEG_DIR)/config -I$(JPEG_DIR)/src
JPEG_INPUTS = $(wildcard $(JPEG_DIR)/config/*.h $(JPEG_DIR)/src/*.h $(JPEG_DIR)/src/*.c)
# 8-bit lossy decoding only (D7 E4, D-166): the 12-bit and 16-bit wrappers and the 8-bit
# lossless modules (jddiffct-8, jdlossls-8) stay vendored but are not linked; the 19 module
# initialisers jdmaster.c still names are defined in libsplitweb/src/sw_jprec.c, each failing
# with JERR_NOT_COMPILED. A libjpeg-turbo update must revalidate it (libjpeg-turbo/PROVENANCE).
JPEG_COMMON = jcomapi jdapimin jdhuff jdinput jdlhuff jdmarker jdmaster jdphuff jmemmgr jpeg_nbits
JPEG_8 = jdcoefct jddctmgr jdmerge jidctflt jidctfst jidctint jidctred jquant1 jquant2 \
         jdcolor jdmainct jdpostct jdsample jutils
JSRC = $(addprefix $(JPEG_DIR)/src/,$(addsuffix .c,$(JPEG_COMMON))) \
       $(addprefix $(JPEG_DIR)/src/wrapper/,jdapistd-8.c $(addsuffix -8.c,$(JPEG_8))) \
       $(TP)/../libsplitweb/src/sw_jprec.c
JPEG_DEF = -DSW_JPEG_TURBO
ifeq ($(JPEG),turbo-mmx)
JPEG_DEF += -DSW_JPEG_MMX
# jpeg_nbits.c holds only the encoders' 64 KiB bit-count table, which upstream leaves out of
# i386 SIMD builds (the file is then empty); no decoder module references it.
JSRC := $(filter-out %/jpeg_nbits.c,$(JSRC))
# The upstream i386 MMX decoder routines (jdcolext-mmx.asm and jdmrgext-mmx.asm are
# included by jdcolor-mmx.asm and jdmerge-mmx.asm). NASM 3.02, COFF (win32) output:
# 32-byte section alignment, cdecl entry points with a leading underscore.
JPEG_MMX_ASM = $(addprefix $(JPEG_DIR)/simd/i386/,jdcolor-mmx.asm jdsample-mmx.asm \
               jdmerge-mmx.asm jidctint-mmx.asm jidctfst-mmx.asm jidctred-mmx.asm)
JPEG_MMX_OBJ = $(notdir $(JPEG_MMX_ASM:.asm=.obj))
JPEG_INPUTS += $(wildcard $(JPEG_DIR)/simd/*.h $(JPEG_DIR)/simd/nasm/*.inc $(JPEG_DIR)/simd/i386/*.asm)
NASM ?= nasm
NASM_VERSION = 3.02
NASMFL = -fwin32 -DWIN32 -I$(JPEG_DIR)/simd/nasm/ -I$(JPEG_DIR)/simd/i386/
# $(call nasm_mmx,outdir): assembles the MMX objects with the pinned NASM.
nasm_mmx = $(NASM) -v | grep -q '^NASM version $(NASM_VERSION) ' || \
           { echo "NASM $(NASM_VERSION) is required ($(NASM))"; exit 1; }; \
           for f in $(JPEG_MMX_ASM); do \
               $(NASM) $(NASMFL) -o $(1)/$$(basename $$f .asm).obj $$f || exit 1; done
endif
else
$(error JPEG must be ijg, turbo or turbo-mmx)
endif

# Notice files for developer packages (the release package: client-win32/release/mkpkg.py).
# libsplitweb/src/sw_pal8_inverse.c, derived from libjpeg-turbo's jquant2.c (IJG), is built in
# every configuration, so libjpeg-turbo's README.ijg and LICENSE.md always go with a binary;
# the IJG 9f configuration adds that library's README (D-157).
JPEG_NOTICE_FILES = JPEG-IJG.TXT JPEG-LIC.TXT
jpeg_notices = cp $(TP)/libjpeg-turbo/README.ijg $(1)/JPEG-IJG.TXT && \
               cp $(TP)/libjpeg-turbo/LICENSE.md $(1)/JPEG-LIC.TXT
ifeq ($(JPEG),ijg)
JPEG_NOTICE_FILES += IJG-9F.TXT
jpeg_notices += && cp $(TP)/libjpeg/README $(1)/IJG-9F.TXT
endif

CODECSRC = $(ZSRC) $(JSRC)
CODEC_INPUTS = $(CODECSRC) $(JPEG_INPUTS) $(wildcard $(TP)/zlib/*.h) $(TP)/codecs.mk
JPEG_MMX_OBJ ?=
