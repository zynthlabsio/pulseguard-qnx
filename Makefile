# PulseGuard - host Makefile for QNX SDP 8.0
#
# Usage (once per shell, from the SDP installation directory):
#     source ~/qnx800/qnxsdp-env.sh
#     make                        # QEMU x86_64 build (default)
#     make TARGET=gcc_ntoaarch64  # aarch64 build (e.g. Raspberry Pi 5)
#     make clean
#
# Toolchain: qcc from QNX SDP 8.0 (verified with SDP 8.0.6).

TARGET ?= gcc_ntox86_64
QCC    ?= qcc
CFLAGS ?= -O2 -g

# NOTE: no -std=c11 here. Under strict ISO C mode the QNX SDP headers
# hide QNX-specific declarations (the iofunc_ocb_t typedef behind
# RESMGR_OCB_T among them), which breaks the resmgr structs; qcc's
# default language mode exposes the full QNX API.
ALLFLAGS = -V$(TARGET) $(CFLAGS) -Wall -Wextra -Iinclude

all: vitalsd sensor monitor

vitalsd: src/vitalsd.c include/vitals.h
	$(QCC) $(ALLFLAGS) -o $@ src/vitalsd.c

sensor: src/sensor.c include/vitals.h
	$(QCC) $(ALLFLAGS) -o $@ src/sensor.c -lm

monitor: src/monitor.c include/vitals.h
	$(QCC) $(ALLFLAGS) -o $@ src/monitor.c

clean:
	rm -f vitalsd sensor monitor

.PHONY: all clean
