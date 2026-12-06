#!/usr/bin/env bash
# deploy.sh - Copy the PulseGuard binaries and the on-target demo
# script to a running QNX 8.0 QEMU target over SSH.
#
# Run from the repository root AFTER `make` and after the target has
# booted (scripts/run-qemu.sh in another terminal).
#
# Environment overrides:
#     QNX_SSH_TARGET   default root@localhost - set to the user your
#                      image logs in as, if different
#     QNX_SSH_PORT     default 2222 (matches run-qemu.sh hostfwd)
#
# The image must have been built with your SSH key
# (mkqnximage --ssh-ident=$HOME/.ssh/id_ed25519.pub). If SSH login is
# refused, see the "SSH contingency" note in README.md.

set -euo pipefail

PORT="${QNX_SSH_PORT:-2222}"
DEST="${QNX_SSH_TARGET:-root@localhost}"

for f in vitalsd sensor monitor scripts/demo-target.sh; do
    if [ ! -f "$f" ]; then
        echo "deploy.sh: $f not found - run from the repo root after make" >&2
        exit 1
    fi
done

scp -P "$PORT" vitalsd sensor monitor scripts/demo-target.sh "$DEST:/tmp/"
ssh -p "$PORT" "$DEST" 'chmod +x /tmp/vitalsd /tmp/sensor /tmp/monitor /tmp/demo-target.sh'

echo "Deployed to $DEST:/tmp"
echo "On the target, run:  sh /tmp/demo-target.sh"
