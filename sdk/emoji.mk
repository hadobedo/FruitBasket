# Emoji as pictures (sdk/emoji/fb_emoji.h), for an app that wants them seen: the game's fonts have none, and the client
# already takes them out of text (runtime/emoji_text.h). Opt-in: the pictures add about 940 KB to the app. Include it
# before app.mk (a plain payload: add $(FB_EMOJI_SRC) to its sources and $(FB_EMOJI_CFLAGS) to its flags, and make
# $(FB_EMOJI_DATA) before compiling):
#   include ../../sdk/emoji.mk
#   include ../../sdk/app.mk
# Needs the Noto Color Emoji font and Unicode's emoji-test.txt on the build machine (Debian / Ubuntu:
# fonts-noto-color-emoji unicode-data) and python3 with Pillow.
FB_EMOJI_DIR    := $(patsubst %/,%,$(dir $(lastword $(MAKEFILE_LIST))))/emoji
FB_EMOJI_OUT    ?= build
FB_EMOJI_DATA   := $(FB_EMOJI_OUT)/fb_emoji_data.h
FB_EMOJI_SRC    := $(FB_EMOJI_DIR)/fb_emoji.c
FB_EMOJI_CFLAGS := -I$(FB_EMOJI_DIR) -I$(FB_EMOJI_OUT)
APP_SRCS        += $(FB_EMOJI_SRC)
APP_CFLAGS      += $(FB_EMOJI_CFLAGS)
APP_DEPS        += $(FB_EMOJI_DATA) $(FB_EMOJI_DIR)/fb_emoji.h

FB_EMOJI_GOAL := $(.DEFAULT_GOAL)   # (its rule must not become the Makefile's default goal)
$(FB_EMOJI_DATA): $(FB_EMOJI_DIR)/emoji.py
	@mkdir -p $(dir $@)
	python3 $(FB_EMOJI_DIR)/emoji.py $@
.DEFAULT_GOAL := $(FB_EMOJI_GOAL)
