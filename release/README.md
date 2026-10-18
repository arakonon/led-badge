# Fertige Firmware

| | |
|---|---|
| Datei | `badgemagic-b1144c.bin` |
| Platine | B1144C (WCH CH582M, USB-C, 2 Tasten), getestet mit `_260404` und `_250901`. Für andere Platinen nicht geeignet |
| Stand | Patches 1–41 aus `docs/firmware.md`, Standard-Build ohne Test- und Diagnoseoptionen |
| Version | `v0.1-64-gb2137f0-dirty` (upstream-Basis `b2137f0` mit eigenen Änderungen) |
| SHA-256 | `af03a7c27fd6b2c585bd8e7abfb472f61f386194d24931b397201e7c05e2302f` |

Flashen: `tools/setup_toolchain.sh --flash-only`, dann `tools/flash_firmware.sh` (nimmt diese Datei, wenn kein
eigener Build vorhanden ist). Anleitung in der `README.md` im Hauptordner.

Erzeugt mit `tools/build_firmware.sh --release`.
