#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-only
"""Count matching unfragmented Ethernet/IPv4 UDP headers in a local classic pcap."""
import argparse
from collections import Counter
import ipaddress
import json
from pathlib import Path
import re
import struct

def summarize(stream, roles):
    port = roles["port"]
    if type(port) is not int or not 1 <= port <= 65535:
        raise ValueError
    mac = roles["peer_mac"]
    if not re.fullmatch(r"(?:[0-9A-Fa-f]{2}:){5}[0-9A-Fa-f]{2}", mac):
        raise ValueError
    peer = bytes.fromhex(mac.replace(":", ""))
    main = ipaddress.IPv4Address(roles["main_ipv4"]).packed
    order = {bytes.fromhex("d4c3b2a1"): "<", bytes.fromhex("a1b2c3d4"): ">"}[stream.read(4)]
    major, minor, _, _, snap, link = struct.unpack(order + "HHIIII", stream.read(20))
    if (major, minor, link) != (2, 4, 1) or not snap:
        raise ValueError
    counts = Counter()
    while header := stream.read(16):
        _, _, captured, original = struct.unpack(order + "IIII", header)
        if captured > min(snap, original, 16 * 1024 * 1024):
            raise ValueError
        frame = stream.read(captured)
        if len(frame) != captured:
            raise ValueError
        if len(frame)<34 or frame[12:14]!=b"\x08\x00" or frame[14]>>4!=4 or frame[23]!=17:
            continue
        ihl = (frame[14] & 15) * 4
        if ihl < 20 or len(frame) < 14 + ihl + 8 or int.from_bytes(frame[20:22],"big") & 0x3fff:
            continue
        sport, dport, length = struct.unpack_from("!HHH",frame,14+ihl)
        total = int.from_bytes(frame[16:18],"big")
        if not 8 <= length <= total-ihl or total+14 > original or port not in (sport,dport):
            continue
        if frame[6:12]==peer and dport==port:
            role = "peer_request"
        elif frame[30:34]==main and sport==port:
            role = "reply_to_main_candidate"
        elif frame[26:30]==main:
            role = "main_request" if dport==port else "main_reply"
        else:
            role = "other"
        counts[role] += 1
    return dict(counts)

def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--pcap", required=True, type=Path)
    parser.add_argument("--roles", required=True, type=Path)
    args = parser.parse_args()
    try:
        roles = json.loads(args.roles.read_text())
        with args.pcap.open("rb") as stream:
            print(json.dumps(summarize(stream,roles),sort_keys=True))
    except (OSError, KeyError, ValueError, TypeError, struct.error):
        parser.exit(1, "Invalid or unreadable local input.\n")

if __name__ == "__main__":
    main()
