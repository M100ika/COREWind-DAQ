# COREWind DAQ

Information and data acquisition system for gearbox efficiency testing.

## System

**Sensors:** 2 × ZJ-2000AF torque/speed sensors (four pulse channels total), 2 × DS18B20 thermometers; 2 extra pulse channels reserved.

**Acquisition:** ESP32-S3 N16R8 captures raw pulse counts/frequencies and temperature. Signal conditioning is provisionally based on 2 × LM393 dual comparators (not galvanically isolated). Sensor analog/pulse electrical characteristics and calibration must be verified before operation.

**Network and storage (target):** Raspberry Pi provides an offline Wi-Fi access point, measurement receiver/server, web GUI, and persistent CSV archive on the **Pi microSD**. ESP32 joins Pi's Wi-Fi as a client.

**Current phase — standalone ESP32:** until the Pi is installed, the ESP32 runs its own Wi-Fi access point (`COREWind-DAQ`, http://192.168.4.1), serves the web GUI and API, records sessions as CSV on its own microSD module (GPIO39–42), and shows status on an I2C display (GPIO21/47). See [firmware/README.md](firmware/README.md).

**User interface:** Live measurements, experiments (4 gearboxes × 9 regimes), sensor calibration, diagnostics, and archival downloads.

## Repository layout

```text
firmware/           ESP32-S3 PlatformIO firmware (implemented: standalone mode, embedded web GUI)
server/             Raspberry Pi Python backend (planned)
docs/               Hardware, protocol, calibration, deployment
.github/workflows/  Continuous integration (firmware build + host unit tests)
```

Quick start:

```bash
cd firmware
cp include/secrets.example.h include/secrets.h   # set passwords
pio run -e esp32s3 -t upload --upload-port /dev/ttyACM0
pio test -e native
```

## Documentation

- [Hardware: wiring, power, signal conditioning, ESP32-S3 pinout](docs/hardware.md) (Russian)
- [Schematic](docs/diagrams/SCH_Schematic1_2026-12-08.pdf) and [PCB](docs/diagrams/PCB_PCB1_2026-12-08.pdf) of the signal-conditioning board (EasyEDA, V1.0)
- [Firmware: build, flash, operation, verification status](firmware/README.md) (Russian)
- [Protocol: HTTP API, record fields, statuses, CSV/event/metadata files](docs/protocol.md) (Russian)

## Status

- **Signal-conditioning board:** single-layer PCB milled on an LPKF machine and assembled.
- **Firmware (standalone mode): implemented.** Verified on the test bench (2026-12-08): ZJ1 torque channel (~10.03 kHz at zero load), both DS18B20 probes, microSD session recording and download (32 GB SDHC), Wi-Fi AP and web GUI with two clients. ZJ1 speed channel, ZJ2 and the display are **not yet verified** — see the status table in [firmware/README.md](firmware/README.md#статус-проверки).
- Raspberry Pi server and ESP→Pi uplink: not started.
- No calibration exists: torque, power and efficiency are reported as `UNCALIBRATED` until an operator saves one. Do not interpret illustrations or example readings as validated measurements.

Project URL: https://github.com/M100ika/COREWind-DAQ
