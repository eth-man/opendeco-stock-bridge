#!/bin/sh
# SPDX-License-Identifier: GPL-2.0-only
set -eu
[ "$#" -eq 1 ] || exit 2
command -v ip >/dev/null
command -v unshare >/dev/null
unshare --user --map-root-user --net sh -ec '
    ip link add testap type veth peer name testpeer
    ip link add testbr type bridge
    ip link set testap master testbr
    ip link set testap up
    ip link set testpeer up
    ip link set testbr up
    exec "$1"
' sh "$1"
