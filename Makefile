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

# -std=gnu11 matches the language mode used by projects verified to
# build against SDP 8.0 (strict -std=c11 is for host-only code).
ALLFLAGS = -V$(TARGET) $(CFLAGS) -Wall -Wextra -std=gnu11 -Iinclude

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
