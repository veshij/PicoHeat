# Development and testing

## Generate MQTT Discovery

[entities.json](../entities.json) is the native MQTT device Discovery document with a placeholder device ID and two `SESSION_TOKEN` command paths. [generate.py](../generate.py) inserts the software version and generates [Version.h](../HeaterMonitor/Version.h) and [Schema.h](../HeaterMonitor/Schema.h) for the firmware and Discovery topics. At runtime the firmware inserts the hardware ID and session-specific command topics.

```sh
python generate.py
git diff --exit-code -- HeaterMonitor/Schema.h HeaterMonitor/Version.h
```

The checked-in headers are sufficient for a normal build. Regenerate them after editing the registry or the release version and commit the generated files with the changes. Keep live Discovery configurations and session topics out of the repository.

`tests/verify.py` pins a SHA-256 fingerprint of the 297 sorted `(platform, unique_id, default_entity_id)` triples from `eb285f5`. Regenerating headers leaves this independent baseline intact. If a migration changes IDs, review the exact differences and document the migration before updating the fingerprint.

## Run host tests

Use Python 3.11, Zig 0.14.1 and Arduino-Pico 6.5.0 with the BearSSL sources. Pass the core version directory containing `tools/libbearssl/bearssl` to `--core`. Use `--zig` to specify the compiler path if needed. Run these commands from the repository root.

```sh
python -m pip install -r requirements-test.txt
python tests/test_setup.py
python tests/run.py --core "/path/to/rp2040/hardware/rp2040/6.5.0"
```

The receive-path test uses the bundled coreMQTT sources in vendor/src. The full test runner builds ten host programs in `build/host` with the `.exe` suffix on all platforms. Leave Python assertions enabled. The MQTT test starts a temporary loopback broker. The suite requires no live credentials, physical board or Home Assistant server.

| Test | Coverage |
| --- | --- |
| `network` | Real sketch with simulated hardware, USB pairing, USB command rejection and persistent polling preferences, Wi-Fi and TCP loss, independent signed command subscriptions, read-only mode and bank reset across Pause and Resume, single sample publication, Discovery and reconnect, DNS and SNTP recovery |
| `mqtt_input` | Embedded coreMQTT 2.3.1 with a loopback broker, synthetic TCP fragments, independent SUBACK results, timeout, recovery and a poll deadline |
| `check`, `banks` | CRC, frames, LCD, scheduler, persisted Pause after profile repair, silent flash failures, STOP and reboot after partial writes, 55 state fields, 15 base registers, 11 additional sections and fair bank scheduling during faults or repeated dial changes |
| `setback`, `availability` | Change and clear after restart, limits, interlocks, timestamp limits, invalid and out-of-range number reset, HA readiness, rejected requests after success and external Setback cancellation at the dial setting |
| `reader` | Simulated PIO, TX FIFO stall, RX FIFO overflow and recovery, deadline on the first byte of set and clear, lost echo, missing readback, raw frame counts, partial scans, shared bank 0 failure counter, open pins and CRC errors |
| `direct`, `remote` | Discovery size, interrupted uploads, timeout and PUBACK checks, 297 entity IDs, command topics, signatures, STOP challenge invalidation, replay protection and flash verification for all setup records and write lockout until reboot |
| `history`, `loopback.py` | Two-client isolation, ring rotation, failed and partial erases, early disconnects, interrupted writes, delayed acknowledgments, retry backoff across rollover, read-only recovery, profile-independent USB recovery, QoS downgrade, SQLite migrations and transactions |
| `test_setup.py` | USB profile format, mixed-case pairing keys, field limits and rejection of a mismatched chip ID, a stored broker or an out-of-order setup step or recovery mode |

## Validation scope

The `coremqtt-dev` build has passed compilation, Discovery generation, host simulation and loopback MQTT tests. The simulator checks control availability through readiness messages. Physical bench testing and Home Assistant UI verification are still pending for 1.15. Bench tests with 1.12 confirmed direct broker connectivity, Discovery, flash logging and live telemetry.

## Before committing

Exclude firmware binaries, live logs, EEPROM dumps, keys and local profiles. Inspect `git diff --cached`, including examples and new files. The [notices](../notices) directory contains third-party license terms. No license has been selected for the project's own code.
