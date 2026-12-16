# Radio stations of your own (runtime/fbstation.h). Apps: add to the Makefile after including app.mk:
#   include ../../sdk/station.mk
#   APP_SRCS += $(FB_STATION_SRC)
# A plain payload: include this file and add $(FB_STATION_SRC) to its sources (with kwrap.mk's lock: sdk/kwrap.mk).
FB_STATION_SRC := $(patsubst %/,%,$(dir $(lastword $(MAKEFILE_LIST))))/runtime/fbstation.c
