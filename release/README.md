# Fertige Firmware

| | |
|---|---|
| Datei | `badgemagic-b1144c.bin` |
| Platine | B1144C (WCH CH582M, USB-C, 2 Tasten). Für andere Platinen nicht geeignet |
| Stand | Patches 1–36 aus `docs/firmware.md`, Standard-Build ohne Test- und Diagnoseoptionen |
| Version | `v0.1-64-gb2137f0-dirty` (upstream-Basis `b2137f0` mit eigenen Änderungen) |
| SHA-256 | `768517d372a9e8361a4f57e2721d58406defc6e3ff2ea81d32237c101ddaa637` |

Flashen: `tools/setup_toolchain.sh --flash-only`, dann `tools/flash_firmware.sh` (nimmt diese Datei, wenn kein
eigener Build vorhanden ist). Anleitung in der `README.md` im Hauptordner.

Erzeugt mit `tools/build_firmware.sh --release`.
