# Development and testing

## Generate MQTT Discovery

[entities.json](../entities.json) uses the original bridge registry format and a placeholder device ID. [generate.py](../generate.py) sets the firmware version to 1.13, adapts topics and templates, and generates [Schema.h](../HeaterMonitor/Schema.h). At runtime the firmware inserts the hardware ID and session-specific command topics.

```sh
python generate.py
git diff --exit-code -- HeaterMonitor/Schema.h
```

The checked-in header is sufficient for a normal build. If you edit the registry, regenerate the header and commit both files together. Keep live Discovery configurations and session topics out of the repository.

## Run host tests

Use Python 3.11, Zig 0.14.1 and Arduino-Pico 6.5.0 with the BearSSL sources. Pass the core version directory containing `tools/libbearssl/bearssl` to `--core`. Use `--zig` to specify the compiler path if needed. Run these commands from the repository root.

```sh
python -m pip install -r requirements-test.txt
python tests/test_setup.py
python tests/run.py --core "/path/to/rp2040/hardware/rp2040/6.5.0"
```

The test runner builds seven host programs in `build/host` with the `.exe` suffix on all platforms. Leave Python assertions enabled. The MQTT test starts a temporary loopback broker. The suite requires no live credentials, physical board or Home Assistant server.

| Test | Coverage |
| --- | --- |
| `check`, `banks` | CRC, frames, LCD, scheduler, 15 base registers and 11 additional sections |
| `setback`, `availability` | Change and clear after restart, limits, interlocks and Home Assistant readiness |
| `direct`, `remote` | Discovery size, 297 entity IDs, command topics, signatures and replay protection |
| `history`, `loopback.py` | Ring rotation, interrupted writes, lost acknowledgments, retries and SQLite transactions |
| `test_setup.py` | USB profile format, field limits and rejection of a mismatched chip ID |

## Validation scope

Version 1.13 has passed compilation, Discovery generation, host simulation and loopback MQTT tests. The simulator checks control availability through readiness messages. Physical bench testing and Home Assistant UI verification are still pending for 1.13. Bench tests with 1.12 confirmed direct broker connectivity, Discovery, flash logging and live telemetry.

## Before committing

Exclude firmware binaries, live logs, EEPROM dumps, keys and local profiles. Inspect `git diff --cached`, including examples and new files. The [notices](../notices) directory contains third-party license terms. No license has been selected for the project's own code.
