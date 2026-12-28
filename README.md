# Stock-compatible OpenWrt AP bridge

**Working stock-compatible AP bridge in the tested Deco mesh.** This initial source release contains three local diagnostic helpers from that work. They inspect lease selection, AP radio state and UDP traffic. Reproducing the complete bridge from public sources remains a separate milestone.

## Status and tests

Test one Ethernet uplink and a single DHCP/RA authority first. Track observed stock build, group role, freshness and revocation separately. Qualify each stock operation on its own. Keep the actual running build visible locally.

## Build and inputs

Document the pinned public source, tool versions, license inventory and offline test entry point with the first source release. Keep owner-supplied radio inputs on the owner’s machine outside the checkout.

## Related project

[openwrt-deco-x20-v4](https://github.com/eth-man/openwrt-deco-x20-v4)

## License and contributions

The license for original contributions is GPL-2.0-only. Preserve existing licenses and notices on upstream files and patches.

## Local diagnostic helpers

* Run `awk -v iface="$IFACE" -v prefix="$CIDR" -v exclude="$EXCLUDED" -f tools/discovery-lease.awk < "$LEASE_INPUT"` with saved single-line IPv4 interface records. Supply a canonical network prefix and optional comma-separated excluded addresses. Success prints the single eligible address for private consumption.
* Run `tools/opendeco-radio-snapshot "$IW_INFO"` on one saved interface record. Success prints its AP channel and frequency. Select each interface locally and redirect the summary to the desired destination.
* Run `tools/summarize_udp.py --pcap "$CAPTURE" --roles "$ROLES"` with a private JSON object containing peer_mac, main_ipv4 and integer port. The reader handles microsecond classic Ethernet pcaps and counts matching untagged, unfragmented IPv4 UDP headers by role. Keep all inputs local. Output contains aggregate counts only.
