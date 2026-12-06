#!/usr/bin/env bash
# run-qemu.sh - Boot the QNX 8.0 QEMU image built by mkqnximage, using
# QEMU user-mode networking with the guest SSH port forwarded to host
# port 2222 (bridge networking, which `mkqnximage --run` uses, often
# leaves the guest unreachable on laptops).
#
# Usage:
#     scripts/run-qemu.sh [QNXVM_DIR]
#
# QNXVM_DIR is the mkqnximage project directory (the one containing
# output/); default ~/qnxvm. Run it in its own terminal and leave it
# open while you work - Ctrl-A then X quits QEMU.
#
# The qemu command line follows the pattern used by the QNX SDP 8.0
# quick-start material: the IFS is passed with -kernel (it is a
# multiboot image) and -cpu max is required, otherwise the QNX kernel
# may stop early on a CPUID check.

set -euo pipefail

QNXVM_DIR="${1:-$HOME/qnxvm}"
cd "$QNXVM_DIR"

if [ -f output/disk-qemu.vmdk ]; then
    DRIVE="file=output/disk-qemu.vmdk,if=ide,id=drv0"
elif [ -f output/disk-qemu ]; then
    DRIVE="file=output/disk-qemu,format=raw,if=ide,id=drv0"
else
    echo "run-qemu.sh: no disk image under $QNXVM_DIR/output -" >&2
    echo "build it first:  mkqnximage --type=qemu --arch=x86_64 --build" >&2
    exit 1
fi

exec qemu-system-x86_64 -smp 2 --cpu max -m 1G \
    -drive "$DRIVE" \
    -netdev user,id=net0,hostfwd=tcp::2222-:22 \
    -device virtio-net-pci,netdev=net0,mac=52:54:00:ff:98:86 \
    -pidfile output/qemu.pid -nographic -kernel output/ifs.bin \
    -serial mon:stdio \
    -object rng-random,filename=/dev/urandom,id=rng0 \
    -device virtio-rng-pci,rng=rng0
