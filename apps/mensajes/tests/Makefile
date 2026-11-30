# P4OS - Mensajes: the protocol's tests, on the computer.
#
#   make -C apps/mensajes/tests test     the crypto and TL against vectors.h
#   make -C apps/mensajes/tests cli      mj_cli, a client in a terminal for
#                                        tools/fake_telegram.py
#
# The binaries go to $(OUT) (the scratchpad of whoever runs it is a good
# place); by default a build/ beside this file, which git ignores.

OUT   ?= build
ROOT  := ../../..
MAIN  := ../main
CC    ?= cc
CFLAGS ?= -O2 -g -Wall -Wextra -Wno-unused-parameter -Wno-sign-compare -Wno-missing-field-initializers
CFLAGS += -DMJ_HOST -I$(MAIN) -I. -I$(ROOT)/components/monocypher/include

CORE := $(MAIN)/mj_tl.c $(MAIN)/tl_schema.c $(MAIN)/mj_crypto.c $(MAIN)/mj_port.c $(MAIN)/mj_tinfl.c \
        $(ROOT)/components/monocypher/monocypher.c $(ROOT)/components/monocypher/monocypher-ed25519.c
MTP  := $(MAIN)/mj_mtp.c $(MAIN)/mj_api.c $(MAIN)/mj_store.c

# libopus's decoder, fixed point (main/opus/VENDOR.md)
OPUS_DIR := $(MAIN)/opus
OPUS_SRC := $(wildcard $(OPUS_DIR)/src/*.c $(OPUS_DIR)/celt/*.c $(OPUS_DIR)/silk/*.c)
OPUS_FLAGS := -DOPUS_BUILD -DFIXED_POINT -DDISABLE_FLOAT_API -DVAR_ARRAYS -I$(OPUS_DIR)/include \
              -I$(OPUS_DIR)/celt -I$(OPUS_DIR)/silk -I$(OPUS_DIR)/silk/fixed -I$(OPUS_DIR)/src

# libwebp's decoder (main/webp/VENDOR.md)
WEBP_DIR := $(MAIN)/webp
WEBP_SRC := $(wildcard $(WEBP_DIR)/src/dec/*.c $(WEBP_DIR)/src/dsp/*.c $(WEBP_DIR)/src/utils/*.c)
WEBP_FLAGS := -DHAVE_CONFIG_H -I$(WEBP_DIR)

.PHONY: test cli vectors voice webp

vectors: vectors.h
vectors.h: vectors.py ../tools/mtproto_ref.py ../tools/tl_schema.py ../tools/schema/layer234.tl
	python3 vectors.py > vectors.h

$(OUT)/test_crypto: test_crypto.c vectors.h $(CORE) $(MAIN)/*.h
	@mkdir -p $(OUT)
	$(CC) $(CFLAGS) -o $@ test_crypto.c $(CORE)

test: $(OUT)/test_crypto
	$(OUT)/test_crypto

$(OUT)/mj_cli: mj_cli.c $(CORE) $(MTP) $(MAIN)/*.h
	@mkdir -p $(OUT)
	$(CC) $(CFLAGS) -o $@ mj_cli.c $(CORE) $(MTP)

cli: $(OUT)/mj_cli

$(OUT)/test_voice: test_voice.c $(MAIN)/mj_ogg.c $(MAIN)/mj_port.c $(OPUS_SRC) $(MAIN)/*.h
	@mkdir -p $(OUT)
	$(CC) $(CFLAGS) $(OPUS_FLAGS) -Wno-unused-function -o $@ test_voice.c $(MAIN)/mj_ogg.c $(MAIN)/mj_port.c $(OPUS_SRC)

# make voice VOICE=v.ogg REF=v.s16 (ffmpeg -c:a libopus -i v.ogg -f s16le -ac 1 -ar 48000 v.s16)
voice: $(OUT)/test_voice
	$(OUT)/test_voice $(VOICE) 48000 $(REF)

$(OUT)/test_webp: test_webp.c $(MAIN)/mj_webp.c $(MAIN)/mj_port.c $(WEBP_SRC) $(MAIN)/*.h
	@mkdir -p $(OUT)
	$(CC) $(CFLAGS) $(WEBP_FLAGS) -Wno-unused-function -o $@ test_webp.c $(MAIN)/mj_webp.c $(MAIN)/mj_port.c $(WEBP_SRC)

# make webp: the test files (Pillow) and the decoder against them
webp: $(OUT)/test_webp
	$(OUT)/test_webp $$(python3 webp_refs.py $(OUT)/webp)
