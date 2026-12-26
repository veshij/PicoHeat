# Home Assistant and MQTT

The Pico connects directly to the broker used by Home Assistant's MQTT integration. Port 1883 carries unencrypted traffic. Use a trusted, isolated network and a dedicated broker account. Restrict command publishing to authorized clients. The archive subscriber only needs read access to the history topic.

## Check availability without changing the temperature

1. Make sure the legacy PicoHeat bridge is stopped. Start [bench polling](setup.md) and open **PicoHeat** under the MQTT integration. Check `build` and `read_only` in `ha/status`. The control checks below assume `read_only=false`.
2. Wait for the Pico clock to synchronize and at least two polls to succeed. Check that the history status reports UTC known. The Pico reads the model and limits first, then the settings. Check **Automatic polling**, **Effective setpoint**, **Dial setting** and **Heat request**.
3. For example, with an active Setback of 130 °F and the dial at 131 °F, a healthy idle bench should enable **Setback temperature (bench)** and **Clear Setback (bench)**. Inspect both controls without entering a value or pressing the button.
4. If the clear button is unavailable, inspect B1 R0. A value of 32767 means no Setback is active. Matching dial and effective temperatures alone cannot establish whether Setback is active.

| Bench state in 1.15 | Setback number | Clear button |
| --- | --- | --- |
| Active Setback with consistent readings, controller idle | Available | Available |
| No Setback, effective setpoint matches dial | Available if the range is valid | Unavailable |
| Missing clock synchronization, stale data, polling paused, read-only mode, fault, heat request or missing connection confirmation | Unavailable | Unavailable |

Home Assistant displays a 55–155 °F range in 0.1 °F steps. When the dial restores a target outside this range, the Pico sends the [MQTT Number reset payload](https://www.home-assistant.io/integrations/number.mqtt/) `None` to clear the old value. The effective setpoint sensor still reports the actual target. Missing, invalid or stale readings also reset the number to `None` until a valid sample arrives. The LCD can still show the last known reading. The firmware applies the model minimum and caps the maximum at the lower of the dial setting and the model limit. On a command, the Pico refreshes the controller state, performs at most one write and reads back the result. It never retries a write automatically after a lost response.

Version 1.12 lost ownership of an existing Setback on restart. In 1.15 the bench controls can change or clear a Setback created in an earlier session or by another client. The `owned` and `sb_owned` fields describe the current session. A conflicting effective target or a confirmed external change in bank 1 clears the ownership indication, even if the effective target stays at the dial setting. Check `bank/1` for the active Setback and `state` for the effective setpoint.

The 13 entities on `ha/status` stay visible during Pause, lockout and failed controller reads. Each expires after 35 seconds without status updates. Fresh controller readings remain mandatory for the HA controls.

`sb_request` reports the HA request. A fresh, well-formed request denied by the current limits or permissions reports `Rejected` and consumes its timestamp. Duplicate, retained, malformed or stale packets cannot replace that result. `sb_result` still reports the last operation handed to the controller interface.

## Live updates

Each successful poll publishes one non-retained `state` message, even if the temperature stays the same. A new broker connection sends the latest sample once if it is still valid. A status heartbeat or completed Discovery upload does not resend `state`. A newly subscribed dashboard may wait until the next poll. Historical records use a separate topic.

Both `ha/status` and `test/status` report `mode` and `read_only`. A paused read-only session reports `paused` with `read_only=true`. Pause discards partial diagnostic blocks and cached control limits. A gap of at least one minute between block reads also restarts the unfinished block. After Resume the Pico reads product and settings again before allowing HA control.

## Recovery after a disconnect

The main client publishes fresh readings before attempting Discovery. The TCP timeout is 1.8 seconds and MQTT keepalive is 30 seconds. The main client uses coreMQTT to assemble incoming MQTT packets from available TCP bytes. The isolated Discovery client uses coreMQTT to connect and serialize the header, then streams the template and checks the four-byte PUBACK directly. Incomplete packets expire after four seconds from the first buffered byte. A complete packet waiting behind another message can still be dispatched after a longer stall. Discovery separately allows ten seconds for its PUBACK. A failed packet retires its connection. The initial broker handshake can still wait up to four seconds for a response. The local poll target remains ten seconds. Wi-Fi, connection setup and device reads share one event loop. Delays are still possible.

A separate temporary client uses the same broker profile and a distinct client ID. For example, `ph_0123456789ABCDEF_com` publishes readings and `dc_0123456789ABCDEF_com` publishes the retained configuration. The broker must allow both connections at the same time and allow the second ID to publish the device configuration. Check client-ID restrictions if readings work but controls stay unavailable.

Each new main session has new command topics. After at least five seconds the Pico can open the configuration connection during a free part of the poll interval. If the main client still has buffered input, the Pico waits for it to drain before starting the second connection. It sends one block of up to 1152 bytes per loop. A short write, stall, disconnect or missing PUBACK closes only that stream. The Pico retries after at least 30 seconds, without discarding the main connection. A live Home Assistant birth message requests another upload. Duplicate requests during an upload are merged.

Existing sensors can update immediately from a valid sample. New devices need a successful Discovery publication first. Home Assistant controls remain disabled until the broker acknowledges the current session configuration and the regular readiness checks pass. The Pico also waits for a successful SUBACK for each HA command topic. A refused or missing acknowledgment keeps that command unavailable until a successful subscription in a new session. The other control and telemetry remain independent. Broker acknowledgement alone cannot verify the Home Assistant UI. Firmware 1.15 keeps the 1.14 signing context for signed Setback clients. Clients built for 1.13 must switch to this context. Use `PicoHeat/1.14/setback/cmd|` for commands and `PicoHeat/1.14/setback/status|` for status verification. The pairing key can stay the same. This change applies only to external signed clients.

The readiness ping normally runs every 1.5 seconds. While an echo is outstanding, the Pico keeps the token for up to 3.5 seconds. A successful echo establishes freshness for five seconds from the original send time.

An expired Setback or a FIFO timeout before the first byte appears in Setback status. The raw queue includes an FC06 write only once transmission has started. It keeps up to 256 bytes per response in binary form. On publication, the Pico converts them to uppercase hexadecimal in the same JSON field. During both base polling and Setback checks, a failed range check on the assembled sample marks the final base frame as `Out of range`. The raw queue repeats exactly the same packet every 3.5 seconds until the broker echoes it. The field `age_ms` refers to the first send in that session. A reconnect recalculates the age. This queue holds 64 frames in RAM and drops the oldest on overflow. The separate flash journal only stores successful bank 0 samples.

### Reading connection diagnostics

Subscribe to `picoheat/<id>/network/status`. The Pico reports on connection, after signed command subscription results, after a successful Discovery upload and about every ten seconds while online. Counts are since boot. Use USB `NET?` when MQTT is unreachable. Its `stage` field shows the current connection phase. `wifi` means the Pico is waiting for Wi-Fi. `reconnect` means the broker connection is down and the Pico is waiting to retry. `offline` marks a closed session. `ready` describes the main transport only. The `last` field preserves the most recent failure across reconnections.

| Fields | Meaning |
| --- | --- |
| `attempts`, `sessions`, `failures` | Main connection attempts, accepted sessions and observed failures |
| `test_subscription` | Signed polling subscription for `test/cmd`. While pending or denied, `test/status` withholds its nonce and an otherwise ready polling mode becomes `unavailable`. This does not block Setback or local polling. |
| `setback_subscription` | Signed Setback command subscription. USB pairing renews the connection. The Pico withholds the Setback challenge until the broker grants this subscription. |
| `raw_subscription` | Raw echo subscription state (`pending`, `granted` or `denied`). Without an echo, the oldest unconfirmed raw frame stays queued until confirmation or eviction. |
| `last_failure`, `last_mqtt_code` | Most recent failing stage and coreMQTT MQTTStatus_t value. A failure outside the library can leave the previous status in place. |
| `uptime_ms`, `connected_ms`, `rssi_dbm` | Device uptime, session age and Wi-Fi signal level |
| `discovery`, `discovery_bytes` | Configuration phase and bytes accepted by the socket for this attempt |
| `discovery_attempts`, `discovery_failures`, `discovery_acks`, `last_discovery_failure` | Configuration attempts, failures, acknowledgements and last failure reason |

## Topic map

An example device ID is `ph_0123456789ABCDEF_com`. The middle part comes from the chip ID. The Pico publishes Discovery configuration to `homeassistant/device/<id>/config`. The following suffixes are relative to `picoheat/<id>/`.

| Suffix | Content |
| --- | --- |
| `state` | Decoded fields, 15 base registers and poll number |
| `raw` | Request and response frames, result and timing |
| `bank/1` through `bank/7` | Additional data with `ok`, `words` and `age_ms`. Bank 4 uses separate subtopics |
| `ha/availability` | Availability of fresh readings |
| `network/status` | Main and Discovery connection diagnostics, published without retention |
| `ha/status` | Mode, automatic polling, receive status and Setback result |
| `ha/setback/state` | Temperature shown by the Setback control |
| `ha/setback/ready`, `ha/clear/ready` | Availability of the number and clear button |
| `test/status`, `setback/status` | Remote polling and control diagnostics |
| `history`, `history/status` | [History batches and queue status](history.md) |

### Home Assistant commands

Discovery provides fresh command topics after each reconnect. The Pico waits for the broker to grant each command subscription and checks the connection with an echo. Restrict publishers using the broker access policy. It accepts only QoS 0 commands delivered with both DUP and RETAIN clear. A timestamp must be newer than the last accepted or rejected well-formed request in the session. Setback changes and clears require a synchronized Pico clock. The Pico resolves pool.ntp.org again every minute until the clock is valid. A request must be younger than six seconds and may lead the Pico clock by at most two seconds. Time in transit, preflight reads, the inter-frame delay and the initial FIFO wait all count against the six-second deadline. At 6000 ms or later the Pico skips the write and reports `Expired`. Keep both clocks synchronized. Without UTC the HA controls stay offline. Polling, live data and history continue with a valid profile.

### Signed client commands

The `test/cmd` and `setback/cmd` handlers in [Remote.h](../HeaterMonitor/Remote.h) verify an HMAC and a shared single-use challenge. These handlers do not check the MQTT header flags. Wait for the relevant subscription grant and use the nonce in `test/status` for polling or the challenge in `setback/status` for Setback. A verified command consumes the challenge. USB `STOP`, signed Pause and reconnects also invalidate it. Obtain a fresh challenge before the next command.

Never publish retained commands on either interface.

## Base registers and units

| Bank 0 | Meaning |
| --- | --- |
| R0, R1 | Right and left thermistor samples |
| R2, R3, R4 | NTC temperature, estimated tank temperature and controller temperature |
| R5 | Dial setting |
| R6, R7 | Status word and fault mask |
| R8, R9 | Reserved word and drive sample |
| R10, R11 | Effective setpoint and hysteresis |
| R12, R13 | Previous setpoint and hysteresis |
| R14 | Reserved |

Raw numeric temperature registers use tenths of a degree Fahrenheit. Use the decoded mode fields for OFF and PILOT. The heat request comes from status bits and cannot confirm flame presence.

## Additional sections

| Topic suffix | Registers | Content |
| --- | --- | --- |
| `bank/3` | R0–7 | Model and limits |
| `bank/1` | R0–2 | Setback, hysteresis and faults |
| `bank/4/cycles` | R72–95 | Cycle counters |
| `bank/4/major`, `bank/4/minor` | R0–31, R64–71 | Event logs |
| `bank/4/calibration`, `bank/4/info` | R32–63, R96–127 | Calibration and information words |
| `bank/6`, `bank/7` | R0–20 each | Diagnostics |
| `bank/2`, `bank/5` | R0–5 each | Factory settings and unidentified fields |

Each successful base poll can read one additional block of up to eight words. The full set fills in gradually. Bank 1 refreshes about once a minute and on changes. Cycle counters refresh about every five minutes. Snapshots can be republished. Use `age_ms` and the poll number to judge freshness. Some interpretations are tentative, so raw words remain available for comparison.

Transient failures on additional diagnostic blocks get one immediate retry in the next available poll. After a second failure the Pico restarts that section from its first word after at least one minute. Repeated delays double up to 15 minutes. The extra slot limit remains one request per valid base scan. Explicit device exceptions on those blocks do not trigger this retry loop. A newly detected fault bit can queue the major and minor event logs sooner than the retry delay. The product, settings and cycle counters keep their own schedules.
