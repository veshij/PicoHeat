# PicoHeat

PicoHeat connects a detached Honeywell WV8860A controller board to Home Assistant through a Raspberry Pi Pico 2 W. The Pico polls the board every 10 seconds, displays live readings on a 16×2 LCD and publishes them directly to an MQTT broker over Wi-Fi. No desktop bridge is required.

> [!WARNING]
> Use PicoHeat only on an isolated bench with a detached board or an emulator. Keep the board disconnected from any gas appliance, valve or burner. The firmware can write Setback values. Never rely on its readings or status flags for safety decisions.

## Features

| Feature | What you can do |
| --- | --- |
| Live display | See estimated tank temperature, effective setpoint and heat request. `Burner ON/OFF` indicates a heat request and cannot confirm flame. The LCD marks stale readings and displays fault codes. |
| Home Assistant | Discover 297 entities automatically over MQTT, including 275 sensors, 20 binary sensors and two Setback controls. |
| Diagnostics | Inspect raw frames, response timing, 15 base registers and 193 words across 11 additional sections. Compare decoded readings with the raw data. |
| Local polling | Keep polling and updating the display during network outages. Pause polling and keep that choice across restarts. |
| Flash history | Store up to 69,120 samples of the 15 base registers in a 3 MiB ring buffer, about eight days at 10-second intervals. |
| Connection recovery | Publish live data first. Send Discovery separately with QoS 1 and monitor retries through [connection diagnostics](docs/mqtt.md#reading-connection-diagnostics). |
| Automatic replay | Send queued samples in order over MQTT at QoS 1 when the connection returns. Save them to a separate database with the optional [SQLite subscriber](history_store.py). |
| Setback control | With a synchronized clock, change or clear a Setback from Home Assistant and verify the result by reading it back. The Pico checks the model, dial limit, operating state and faults before writing. |

## How it works

```mermaid
flowchart LR
    B["Detached board or emulator"] <-->|"GP0 / GP1 via adapter"| P["Pico 2 W"]
    P --> L["16×2 LCD"]
    P <-->|"Store and replay"| F["Flash history"]
    P <-->|"MQTT over Wi-Fi"| M["Mosquitto"]
    M <--> H["Home Assistant"]
    M -->|"History topic"| S["Optional SQLite subscriber"]
```

**Live data and history** use separate MQTT topics. Home Assistant displays current readings. Replaying archived samples does not fill gaps in standard Home Assistant charts.

**Setback** sets a temperature target within the limits of the controller model and the physical dial. On startup the Pico reads the existing setting and waits for an explicit command. It can change or clear a Setback from a previous session or another client.

**Network access** requires a trusted, isolated network. MQTT uses port 1883 without TLS. Use a dedicated broker account and restrict permission to publish control commands.

## Getting started

1. [Build the firmware and set up the bench](docs/setup.md). Configure Wi-Fi and the MQTT broker over USB.
2. [Check the Home Assistant device and explore the register map](docs/mqtt.md). You can verify control availability without changing the temperature.
3. [Set up an optional SQLite archive](docs/history.md) to retain measurements beyond the flash buffer.
4. [Run the host tests](docs/development.md) without a physical Pico.

## Repository layout

| Path | Contents |
| --- | --- |
| [HeaterMonitor](HeaterMonitor) | Arduino sketch, PIO, protocol, LCD, networking and flash storage |
| [entities.json](entities.json) and [generate.py](generate.py) | Entity definitions and MQTT Discovery generator |
| [tools/setup_usb.py](tools/setup_usb.py) | First-time USB setup |
| [tests](tests) | Simulators and tests for the protocol, controls and history |
| [vendor](vendor) | Bundled [coreMQTT 2.3.1](https://github.com/FreeRTOS/coreMQTT/tree/v2.3.1) sources and [license](vendor/LICENSE) |
| [notices](notices) | Third-party notices and licenses |

Examples use a placeholder device ID. The Pico inserts its hardware ID at runtime. Keep Wi-Fi credentials, MQTT passwords and pairing keys out of source control.

## Validation

The development build uses coreMQTT. Check USB `INFO` or MQTT `ha/status` for `build=coremqtt-dev`. The numeric firmware identifier remains 1.14.7. It builds for Pico 2 W and passes host simulation and MQTT loopback tests. Physical bench and Home Assistant testing covered 1.12. The current build still needs verification on a physical bench.
