# Source-only stock mesh compatibility plan

The private X20 v4 bench joined a stock Deco mesh and reported clients. Its working runtime also used a stock firmware filesystem, a device-specific key provider, locally measured identities, and image-specific guards. This repository will not represent those artifacts as independent source. A reproducible release must build from reviewed source and obtain each owner's unit inputs locally.

| Component | Source-release state | Acceptance gate |
| --- | --- | --- |
| AP ingress observation | `tools/ap-ingress-observer.c` builds from source | Isolated bridge/AP restart and parent-death tests; real client attribution still needs station/FDB checks |
| IEEE 1905 discovery and topology | Source-only base and AP/client TLV encoders with explicit inventories, no live transport | Collect fresh AL, interface, AP and authorized client state; validate complete reports against stock reference without frozen frame templates |
| Client reporting | Local collector source is included; stock management handler pending | Join fresh AP ingress, authorized stations, bridge FDB and local leases; show client add, roam and removal without stale rows before any Main-facing integration |
| Stock peer discovery and management | Private runtime relied on stock components | Publish an independently implemented, authenticated protocol client/server with synthetic fixtures and an explicit supported stock firmware matrix |
| Radio and board inputs | Outside this repository | Consume firmware and calibration through a local, digest-checked provisioning process; publish no device keys, backups or household identifiers |
| Install and recovery | Pending in the hardware repository | Build an image from a clean checkout, prove stock fallback, then test repeated cold/warm boots, both jacks and both radios |

Provisioning must be an explicit local step. It should verify the model and hardware revision, explain each required input, read only the owner's selected backup or device source, validate lengths and digests, write private files with restrictive permissions, and never copy them into Git, build logs or support bundles. It must fail if it cannot distinguish this unit's data from another unit's data. The protocol implementation must consume these inputs through documented interfaces rather than embed a particular household's values.

The immediate source milestone is an end-to-end synthetic peer fixture: build the source, provision fixture identities, start the peer and client reporter in isolated namespaces, verify topology/client updates, and stop with no orphaned processes or network state. Only after that milestone can an owner-controlled stock-mesh trial qualify an installable release.
