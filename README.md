# OpenDeco stock mesh bridge research

This repository provides **three local diagnostic tools, source-only AP client observation and a bounded IEEE 1905 encoder**, not a stock Deco mesh bridge. A spare OpenWrt X20 v4 has participated in an owner-controlled stock mesh during private bench tests, but that runtime and its proprietary dependencies are not part of this source release. Cloning this repository will not enroll a node, start an access point or make it appear in the Deco app.

The long-term goal is an optional, independently implemented compatibility component for an OpenDeco node. The node must retain its own management, forwarding and recovery when that component is absent or stops.

## Included tools

| Tool | Local input | Output |
| --- | --- | --- |
| `tools/discovery-lease.awk` | `ip -o -4 addr` records plus an interface, network prefix and optional excluded addresses | Exactly one eligible IPv4 address, or failure |
| `tools/opendeco-radio-snapshot` | One saved `iw dev <interface> info` AP record | AP channel and frequency, or failure |
| `tools/summarize_udp.py` | A local classic Ethernet pcap and a local roles JSON file | Counts of matching IPv4 UDP header directions |

These readers do not send packets or change network configuration. They use caller-selected inputs; no household identifiers or captures are bundled. The UDP reader supports untagged, unfragmented IPv4/UDP in a classic microsecond pcap. A zero count can mean the supplied capture did not observe a direction; it does not establish that a remote service rejected it.

`tools/ap-ingress-observer.c` is a separate receive-only component from the tested client-reporting path. It binds packet sockets to two caller-selected AP interfaces, accepts only IPv4 and ARP headers within a caller-selected network, and writes a root-only, short-lived local observation cache. It follows AP interface deletion and recreation, including an ifindex change. It does not report a client to Main: an application must still confirm current station authorization, bridge forwarding, and freshness before using an observation. It does not read keys or stock firmware.

Build and test it on Linux with `make test`; `make test-netns` also exercises packet sockets, AP down/up, ifindex replacement, and parent-death cleanup in an isolated network namespace. `make DESTDIR="$STAGING_DIR" install` stages the binary without changing the host installation. An OpenWrt supervisor can launch it as root with:

```sh
opendeco-ap-ingress-observer --follow "$LAN_CIDR" "$SUPERVISOR_PID" "$BRIDGE" "$AP_2G" "$AP_5G"
```

The named supervisor must be its actual parent. The observer creates `/tmp/opendeco-ap-ingress/observed` with root-only access, clears AP history on link changes, and exits when its parent dies. The lock file may remain for the next invocation. Supply real interface names and network configuration locally; do not commit household values or cache output.

`tools/client-inventory.sh` consumes that cache together with current authorized `iw` stations, bridge FDB entries, neighbors and optional DHCP leases. A wireless row requires a fresh AP ingress observation and current AP FDB match; a neighbor entry alone cannot qualify it. It refuses stale observations, ambiguous MAC/IP matches, a changed AP ifindex and an invalid 40-character device ID. It emits one JSON array locally; **it does not send it to a Deco**. The device-ID file must contain exactly 40 hexadecimal characters, optionally followed by one newline, and should be kept private. From a trusted local supervisor, run:

```sh
opendeco-client-inventory "$BRIDGE" "$AP_2G" "$AP_5G" "$WIRED_CLIENT_PORT" "$PRIVATE_DEVICE_ID_FILE"
```

`make test` exercises both components with synthetic identities and negative client cases. Keep the JSON output private because it contains client MAC and IP addresses. This collector is a source-only part of the tested client path; the stock management handler that consumes such a snapshot remains unpublished.

`lib/topology.c` encodes IEEE 1905 discovery and type 3 topology responses from a caller-supplied inventory. It validates a type 2 query's peer, frame header and bounded TLVs, then preserves the query's message identifier in its reply; it can include a parent neighbor only when supplied explicitly. `make` builds `libopendeco-topology.a`; `make test` checks synthetic frames and malformed queries. The library has no socket, identity source or interface collector. Its caller must provide fresh AL and interface identities, bridge membership and media information from the running node, then supply its own transport and lifecycle. It is not an enrolled peer.

`lib/ap_tlvs.c` adds AP Operational BSS (131) and, only when stations are present, Associated Clients (132) to a freshly encoded type 3 response. The caller supplies actual radio UIDs, BSSIDs, SSID bytes, authorized station MACs and association age from one current snapshot. The encoder rejects duplicate BSSIDs, a station repeated across BSSs, invalid addresses and oversized output. It does not collect or authorize stations, send packets or claim Agent service 128. `make test` checks a station appearing and then leaving; a separate private, network-disabled fixture exercised the original stock parser with synthetic frames. This is an encoding check, not Main acceptance or client steering.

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

There is no published peer transport, live IEEE 1905 responder, TIPC telemetry service, stock client-report handler, stock authentication implementation, install script or supported firmware matrix here. The local tools do not reproduce the private bench integration by themselves. [The source release plan](docs/source-release-plan.md) tracks each missing piece and its test gate.

Before claiming a supported bridge, the implementation needs a source and dependency review, reproducible tests with synthetic peers, an explicit stock model/build support matrix, enrollment and revocation rules, and tests showing that failures do not interrupt ordinary OpenWrt service. The node's actual OpenDeco build identity must remain distinct from any stock protocol compatibility claim. Stock firmware offers must never become OpenDeco updates.

The hardware source drafts are in [openwrt-deco-x20-v4](https://github.com/eth-man/openwrt-deco-x20-v4). That repository also has no installable image yet.

## License

Original contributions are licensed under GPL-2.0-only; see [LICENSE](LICENSE). This source release contains no vendor firmware, credentials, keys, device backups or private captures.
