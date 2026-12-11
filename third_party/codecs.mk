# Shared decoder source lists (included by the library and the Win32 build).
# Exactly one JPEG configuration is linked. IJG remains the default.
JPEG ?= ijg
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
else ifeq ($(JPEG),turbo)
JPEG_DIR = $(TP)/libjpeg-turbo
JPEG_INC = -I$(JPEG_DIR)/config -I$(JPEG_DIR)/src
JPEG_INPUTS = $(wildcard $(JPEG_DIR)/config/*.h $(JPEG_DIR)/src/*.h $(JPEG_DIR)/src/*.c)
JPEG_COMMON = jcomapi jdapimin jdhuff jdinput jdlhuff jdmarker jdmaster jdphuff jmemmgr jpeg_nbits
JPEG_8_12 = jdcoefct jddctmgr jdmerge jidctflt jidctfst jidctint jidctred jquant1 jquant2
JPEG_8_12_16 = jdcolor jddiffct jdlossls jdmainct jdpostct jdsample jutils
JSRC = $(addprefix $(JPEG_DIR)/src/,$(addsuffix .c,$(JPEG_COMMON))) \
       $(addprefix $(JPEG_DIR)/src/wrapper/,jdapistd-8.c \
       $(addsuffix -8.c,$(JPEG_8_12) $(JPEG_8_12_16)) \
       $(addsuffix -12.c,$(JPEG_8_12) $(JPEG_8_12_16)) \
       $(addsuffix -16.c,$(JPEG_8_12_16)))
JPEG_DEF = -DSW_JPEG_TURBO
JPEG_NOTICE_FILES = JPEG-IJG.TXT JPEG-LIC.TXT
jpeg_notices = cp $(JPEG_DIR)/README.ijg $(1)/JPEG-IJG.TXT && \
               cp $(JPEG_DIR)/LICENSE.md $(1)/JPEG-LIC.TXT
else
$(error JPEG must be ijg or turbo)
endif

CODECSRC = $(ZSRC) $(JSRC)
CODEC_INPUTS = $(CODECSRC) $(JPEG_INPUTS) $(wildcard $(TP)/zlib/*.h) $(TP)/codecs.mk
jpeg_notices ?= :
