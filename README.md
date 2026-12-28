# OpenDeco stock mesh bridge research

This repository currently publishes **three local diagnostic tools**, not a stock Deco mesh bridge. A spare OpenWrt X20 v4 has participated in an owner-controlled stock mesh during private bench tests, but that runtime and its proprietary dependencies are not part of this source release. Cloning this repository will not enroll a node, start an access point or make it appear in the Deco app.

The long-term goal is an optional, independently implemented compatibility component for an OpenDeco node. The node must retain its own management, forwarding and recovery when that component is absent or stops.

## Included tools

| Tool | Local input | Output |
| --- | --- | --- |
| `tools/discovery-lease.awk` | `ip -o -4 addr` records plus an interface, network prefix and optional excluded addresses | Exactly one eligible IPv4 address, or failure |
| `tools/opendeco-radio-snapshot` | One saved `iw dev <interface> info` AP record | AP channel and frequency, or failure |
| `tools/summarize_udp.py` | A local classic Ethernet pcap and a local roles JSON file | Counts of matching IPv4 UDP header directions |

These readers do not send packets or change network configuration. They use caller-selected inputs; no household identifiers or captures are bundled. The UDP reader supports untagged, unfragmented IPv4/UDP in a classic microsecond pcap. A zero count can mean the supplied capture did not observe a direction; it does not establish that a remote service rejected it.

## Local examples

The following synthetic lease record uses a documentation address:

```sh
printf '%s\n' '2: test0 inet 192.0.2.10/24 brd 192.0.2.255 scope global test0' > /tmp/opendeco-address.txt
awk -v iface=test0 -v prefix=192.0.2.0/24 -v exclude=192.0.2.1 \
  -f tools/discovery-lease.awk /tmp/opendeco-address.txt
# 192.0.2.10
```

To inspect an AP record you saved yourself:

```sh
iw dev "$AP_INTERFACE" info > "$PRIVATE_IW_INFO"
tools/opendeco-radio-snapshot "$PRIVATE_IW_INFO"
```

For the UDP summary, create a private JSON file with `peer_mac` (colon-separated MAC), `main_ipv4` and `port` (integer 1–65535), then run:

```sh
python3 tools/summarize_udp.py --pcap "$PRIVATE_CLASSIC_PCAP" --roles "$PRIVATE_ROLES_JSON"
```

The output labels are `peer_request`, `reply_to_main_candidate`, `main_request`, `main_reply` and `other`. They classify observed headers; they do not validate protocol payloads or authentication. Keep captures and the roles file local.

## Current limits

There is no published peer transport, IEEE 1905 responder, TIPC telemetry service, client reporter, stock authentication implementation, install script or supported firmware matrix here. The three tools passed synthetic offline checks, but they do not reproduce the private bench integration by themselves.

Before claiming a supported bridge, the implementation needs a source and dependency review, reproducible tests with synthetic peers, an explicit stock model/build support matrix, enrollment and revocation rules, and tests showing that failures do not interrupt ordinary OpenWrt service. The node's actual OpenDeco build identity must remain distinct from any stock protocol compatibility claim. Stock firmware offers must never become OpenDeco updates.

The hardware source drafts are in [openwrt-deco-x20-v4](https://github.com/eth-man/openwrt-deco-x20-v4). That repository also has no installable image yet.

## License

Original contributions are licensed under GPL-2.0-only; see [LICENSE](LICENSE). This source release contains no vendor firmware, credentials, keys, device backups or private captures.
