#!/bin/sh
# demo-target.sh - Run ON the QNX target (after deploy.sh has copied
# the binaries to /tmp). Starts the supervisor, proves the POSIX file
# interface with cat, then runs the simulated sensor and the bedside
# monitor in demo order.
#
# The monitor runs in the foreground; press Ctrl-C to stop it and see
# the supervisor statistics. vitalsd keeps running afterwards - stop
# it with:  slay vitalsd
#
# `on -p` starts a program at a fixed real-time priority (the daemon
# also raises itself to SCHED_FIFO 50 internally; the sensor runs
# above it so a sample is never delayed by the supervisor).

set -e
BIN="${1:-/tmp}"
cd "$BIN"

echo "== starting vitalsd =="
on -p 50 ./vitalsd &
sleep 1

echo "== /dev/vitals through plain POSIX read (cat) =="
cat /dev/vitals

echo "== starting sensor (demo scenario, 60 s) and monitor =="
on -p 60 ./sensor --scenario demo --duration 60 &
./monitor
